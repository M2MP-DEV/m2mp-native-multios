// SPDX-License-Identifier: MIT
// Protected storage of small secrets (for example saved login tokens) on macOS
// and Linux; the application uses DPAPI on Windows.
//
// The secret is sealed with XChaCha20-Poly1305 (libsodium) under a 32-byte
// key that never lies next to the data:
//   macOS: a generic password in the user's login keychain, accessible after
//          the first unlock and on this device only (no backup or sync moves
//          it to another Mac)
//   Linux: ~/.config/<app name>/credentials.key ($XDG_CONFIG_HOME), owner only;
//          a file other users could read is refused. A desktop keyring
//          (libsecret) can take its place behind the same functions later.
// Output: "m2k1:" + base64(nonce | ciphertext). Empty = nothing protected.
#if !defined(_WIN32)
#include "Platform.h"

#include <sodium.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#endif

namespace
{
	const char PREFIX[] = "m2k1:";
	std::string AdText() { return Platform::AppName() + "-credentials-v3"; }
	const size_t KEY_BYTES = crypto_aead_xchacha20poly1305_ietf_KEYBYTES;

	std::mutex s_lock;
	bool s_bHaveKey = false;
	unsigned char s_abKey[KEY_BYTES];

#if defined(__APPLE__)
	std::string KeychainService() { return Platform::AppName() + "-credentials"; }
	const char KEYCHAIN_ACCOUNT[] = "key-v1";

	CFMutableDictionaryRef Query()
	{
		CFMutableDictionaryRef q = CFDictionaryCreateMutable(nullptr, 0,
			&kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
		CFStringRef service = CFStringCreateWithCString(nullptr, KeychainService().c_str(), kCFStringEncodingUTF8);
		CFStringRef account = CFStringCreateWithCString(nullptr, KEYCHAIN_ACCOUNT, kCFStringEncodingUTF8);
		CFDictionarySetValue(q, kSecClass, kSecClassGenericPassword);
		CFDictionarySetValue(q, kSecAttrService, service);
		CFDictionarySetValue(q, kSecAttrAccount, account);
		CFRelease(service);
		CFRelease(account);
		return q;
	}

	// 1 = read, 0 = no such item, -1 = the keychain refused
	int ReadKey(unsigned char* out)
	{
		CFMutableDictionaryRef q = Query();
		CFDictionarySetValue(q, kSecReturnData, kCFBooleanTrue);
		CFDictionarySetValue(q, kSecMatchLimit, kSecMatchLimitOne);
		CFTypeRef result = nullptr;
		const OSStatus st = SecItemCopyMatching(q, &result);
		CFRelease(q);
		if (st == errSecItemNotFound)
			return 0;
		if (st != errSecSuccess || !result || CFGetTypeID(result) != CFDataGetTypeID())
		{
			if (result)
				CFRelease(result);
			return -1;
		}
		CFDataRef data = static_cast<CFDataRef>(result);
		const bool bOk = CFDataGetLength(data) == static_cast<CFIndex>(KEY_BYTES);
		if (bOk)
			memcpy(out, CFDataGetBytePtr(data), KEY_BYTES);
		CFRelease(result);
		return bOk ? 1 : -1;
	}

	bool WriteKey(const unsigned char* key)
	{
		CFMutableDictionaryRef q = Query();
		CFDataRef data = CFDataCreate(nullptr, key, KEY_BYTES);
		CFDictionarySetValue(q, kSecValueData, data);
		CFDictionarySetValue(q, kSecAttrAccessible, kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly);
		CFStringRef label = CFStringCreateWithCString(nullptr, (Platform::AppName() + " saved logins").c_str(), kCFStringEncodingUTF8);
		CFDictionarySetValue(q, kSecAttrLabel, label);
		const OSStatus st = SecItemAdd(q, nullptr);
		CFRelease(label);
		CFRelease(data);
		CFRelease(q);
		return st == errSecSuccess;
	}
#else
	std::string KeyDir()
	{
		const char* xdg = getenv("XDG_CONFIG_HOME");
		std::string base;
		if (xdg && xdg[0] == '/')
			base = xdg;
		else
		{
			const char* home = getenv("HOME");
			if (!home || home[0] != '/')
				return std::string();
			base = std::string(home) + "/.config";
		}
		const std::string dir = base + "/" + Platform::AppName();
		if (Platform::Detail::App().onUserFolder)
			Platform::Detail::App().onUserFolder(dir);
		return dir;
	}

	// 1 = read, 0 = no file, -1 = unusable (other owner, readable by others, broken)
	int ReadKey(unsigned char* out)
	{
		const std::string dir = KeyDir();
		if (dir.empty())
			return -1;
		const int fd = open((dir + "/credentials.key").c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
		if (fd < 0)
			return errno == ENOENT ? 0 : -1;
		struct stat st;
		char hex[2 * KEY_BYTES + 1] = {};
		const bool bSafe = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == getuid() && (st.st_mode & 077) == 0;
		const ssize_t n = bSafe ? read(fd, hex, 2 * KEY_BYTES) : -1;
		close(fd);
		size_t bin = 0;
		const bool bOk = n == static_cast<ssize_t>(2 * KEY_BYTES)
			&& sodium_hex2bin(out, KEY_BYTES, hex, 2 * KEY_BYTES, nullptr, &bin, nullptr) == 0 && bin == KEY_BYTES;
		sodium_memzero(hex, sizeof(hex));
		return bOk ? 1 : -1;
	}

	bool WriteKey(const unsigned char* key)
	{
		const std::string dir = KeyDir();
		if (dir.empty())
			return false;
		const std::string parent = dir.substr(0, dir.rfind('/'));
		mkdir(parent.c_str(), 0700);
		if (mkdir(dir.c_str(), 0700) != 0 && errno != EEXIST)
			return false;
		const int fd = open((dir + "/credentials.key").c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
		if (fd < 0)
			return false;
		char hex[2 * KEY_BYTES + 2] = {};
		sodium_bin2hex(hex, sizeof(hex) - 1, key, KEY_BYTES);
		hex[2 * KEY_BYTES] = '\n';
		const bool bOk = write(fd, hex, 2 * KEY_BYTES + 1) == static_cast<ssize_t>(2 * KEY_BYTES + 1) && fsync(fd) == 0;
		close(fd);
		sodium_memzero(hex, sizeof(hex));
		return bOk;
	}
#endif

	// The key, made on first use when bCreate. Callers hold s_lock.
	bool Key(bool bCreate)
	{
		if (s_bHaveKey)
			return true;
		if (sodium_init() < 0)
			return false;
		const int r = ReadKey(s_abKey);
		if (r == 1)
			return s_bHaveKey = true;
		if (r < 0 || !bCreate)
			return false;
		unsigned char fresh[KEY_BYTES];
		crypto_aead_xchacha20poly1305_ietf_keygen(fresh);
		WriteKey(fresh);	// fails if another client made its key at the same moment
		sodium_memzero(fresh, sizeof(fresh));
		// read back: whichever key was stored first is the one
		s_bHaveKey = ReadKey(s_abKey) == 1;
		return s_bHaveKey;
	}
}

namespace Platform
{
	std::string ProtectSecret(const std::string& plain)
	{
		std::lock_guard<std::mutex> guard(s_lock);
		if (!Key(true))
			return std::string();

		const std::string ad = AdText();
		const size_t nonceLen = crypto_aead_xchacha20poly1305_ietf_NPUBBYTES;
		std::string sealed(nonceLen + plain.size() + crypto_aead_xchacha20poly1305_ietf_ABYTES, '\0');
		unsigned char* p = reinterpret_cast<unsigned char*>(&sealed[0]);
		randombytes_buf(p, nonceLen);
		unsigned long long clen = 0;
		crypto_aead_xchacha20poly1305_ietf_encrypt(p + nonceLen, &clen,
			reinterpret_cast<const unsigned char*>(plain.data()), plain.size(),
			reinterpret_cast<const unsigned char*>(ad.data()), ad.size(), nullptr, p, s_abKey);
		sealed.resize(nonceLen + static_cast<size_t>(clen));

		std::string b64(sodium_base64_ENCODED_LEN(sealed.size(), sodium_base64_VARIANT_ORIGINAL), '\0');
		sodium_bin2base64(&b64[0], b64.size(), p, sealed.size(), sodium_base64_VARIANT_ORIGINAL);
		b64.resize(strlen(b64.c_str()));
		return std::string(PREFIX) + b64;
	}

	bool UnprotectSecret(const std::string& blob, std::string& out)
	{
		out.clear();
		if (blob.compare(0, sizeof(PREFIX) - 1, PREFIX) != 0)
			return false;
		std::lock_guard<std::mutex> guard(s_lock);
		if (!Key(false))
			return false;

		const std::string b64 = blob.substr(sizeof(PREFIX) - 1);
		std::string sealed(b64.size(), '\0');
		size_t len = 0;
		if (sodium_base642bin(reinterpret_cast<unsigned char*>(&sealed[0]), sealed.size(), b64.data(), b64.size(),
				nullptr, &len, nullptr, sodium_base64_VARIANT_ORIGINAL) != 0)
			return false;
		const std::string ad = AdText();
		const size_t nonceLen = crypto_aead_xchacha20poly1305_ietf_NPUBBYTES;
		if (len < nonceLen + crypto_aead_xchacha20poly1305_ietf_ABYTES)
			return false;
		const unsigned char* p = reinterpret_cast<const unsigned char*>(sealed.data());
		std::string plain(len - nonceLen - crypto_aead_xchacha20poly1305_ietf_ABYTES, '\0');
		unsigned long long plen = 0;
		if (crypto_aead_xchacha20poly1305_ietf_decrypt(reinterpret_cast<unsigned char*>(&plain[0]), &plen, nullptr,
				p + nonceLen, len - nonceLen, reinterpret_cast<const unsigned char*>(ad.data()), ad.size(), p, s_abKey) != 0)
			return false;
		plain.resize(static_cast<size_t>(plen));
		out.swap(plain);
		return true;
	}

	void WipeString(std::string& s)
	{
		if (!s.empty())
			sodium_memzero(&s[0], s.size());
		s.clear();
	}
}
#endif
