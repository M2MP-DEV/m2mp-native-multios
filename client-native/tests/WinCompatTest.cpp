// SPDX-License-Identifier: MIT
// Self test of the POSIX backend of Platform/Compat (Linux, macOS):
// file API with Windows-style paths, mapped views, directory search, INI
// reading, code pages and DBCS steps. Exit code 0 = all checks passed.
#include "WinCompat.h"

#include <string>

#ifdef M2_WINCOMPAT_TEST_CHARSET_FOLD
// Built inside the game client only: also checks that the engine's folding of
// letters a code page lacks (EterLib/ClientCharset.h) yields encodable text.
#include "ClientCharset.h"
#endif

static int g_failed = 0;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); ++g_failed; } } while (0)

static std::string MakeTempDir()
{
	char tmpl[] = "/tmp/m2n-wincompat-XXXXXX";
	const char* d = mkdtemp(tmpl);
	return d ? d : "";
}

static void TestFiles(const std::string& root)
{
	CHECK(CreateDirectoryA((root + "\\Data").c_str(), nullptr));
	CHECK(!CreateDirectoryA((root + "\\Data").c_str(), nullptr) && GetLastError() == ERROR_ALREADY_EXISTS);

	// write with one spelling, read with another (backslashes, other case)
	HANDLE h = CreateFileA((root + "\\Data\\Item.TXT").c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	CHECK(h != INVALID_HANDLE_VALUE);
	std::string payload(200000, 'x');
	for (size_t i = 0; i < payload.size(); ++i)
		payload[i] = char('a' + i % 26);
	DWORD n = 0;
	CHECK(WriteFile(h, payload.data(), DWORD(payload.size()), &n, nullptr) && n == payload.size());
	CHECK(GetFileSize(h, nullptr) == payload.size());
	CloseHandle(h);

	// a case-sensitive volume (Linux) needs the spelling on disk; on a
	// case-insensitive one (APFS default) the given spelling opens as is
	const std::string resolved = M2CompatPath((root + "\\data\\item.txt").c_str());
	const bool caseInsensitive = access((root + "/data/item.txt").c_str(), F_OK) == 0;
	CHECK(resolved == root + "/Data/Item.TXT" || (caseInsensitive && resolved == root + "/data/item.txt"));
	CHECK(GetFileAttributesA((root + "\\DATA").c_str()) & FILE_ATTRIBUTE_DIRECTORY);
	CHECK(GetFileAttributesA((root + "\\nope").c_str()) == INVALID_FILE_ATTRIBUTES);

	h = CreateFileA((root + "\\data\\item.txt").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	CHECK(h != INVALID_HANDLE_VALUE);
	char buf[16] = {};
	CHECK(SetFilePointer(h, 27, nullptr, FILE_BEGIN) == 27);
	CHECK(ReadFile(h, buf, 3, &n, nullptr) && n == 3 && memcmp(buf, "bcd", 3) == 0);
	CHECK(SetFilePointer(h, 0, nullptr, FILE_CURRENT) == 30);

	// mapped view at an offset that is not a page multiple of the mapping
	HANDLE m = CreateFileMappingA(h, nullptr, PAGE_READONLY, 0, 0, nullptr);
	CHECK(m != nullptr);
	SYSTEM_INFO si;
	GetSystemInfo(&si);
	const DWORD off = si.dwAllocationGranularity;
	const char* view = static_cast<const char*>(MapViewOfFile(m, FILE_MAP_READ, 0, off, 1000));
	CHECK(view && memcmp(view, payload.data() + off, 1000) == 0);
	CHECK(UnmapViewOfFile(view));
	CHECK(!UnmapViewOfFile(view));
	CloseHandle(m);
	CloseHandle(h);

	// directory search: "*.*" also lists names without a dot
	FILE* f = fopen((root + "/Data/README").c_str(), "w");
	CHECK(f);
	if (f)
		fclose(f);
	WIN32_FIND_DATAA fd;
	int count = 0, dirs = 0;
	HANDLE fh = FindFirstFileA((root + "\\data\\*.*").c_str(), &fd);
	CHECK(fh != INVALID_HANDLE_VALUE);
	if (fh != INVALID_HANDLE_VALUE)
	{
		do
		{
			++count;
			if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
				++dirs;
		} while (FindNextFileA(fh, &fd));
		FindClose(fh);
	}
	CHECK(count == 4 && dirs == 2);	// . .. Item.TXT README
	fh = FindFirstFileA((root + "\\data\\*.txt").c_str(), &fd);
	CHECK(fh != INVALID_HANDLE_VALUE && strcmp(fd.cFileName, "Item.TXT") == 0);
	if (fh != INVALID_HANDLE_VALUE)
		FindClose(fh);

	// INI file
	f = fopen((root + "/Data/setup.ini").c_str(), "w");
	if (f)
	{
		fputs("[Other]\nkey=wrong\n[Main]\r\n  Key = value one \r\n", f);
		fclose(f);
	}
	char ini[64];
	CHECK(GetPrivateProfileStringA("main", "KEY", "def", ini, sizeof(ini), (root + "\\data\\setup.ini").c_str()) == 9 && strcmp(ini, "value one") == 0);
	GetPrivateProfileStringA("Main", "missing", "def", ini, sizeof(ini), (root + "\\data\\setup.ini").c_str());
	CHECK(strcmp(ini, "def") == 0);

	CHECK(MoveFileA((root + "\\data\\readme").c_str(), (root + "\\data\\moved").c_str()));
	CHECK(CopyFileA((root + "\\data\\moved").c_str(), (root + "\\data\\copy").c_str(), TRUE));
	CHECK(!CopyFileA((root + "\\data\\moved").c_str(), (root + "\\data\\copy").c_str(), TRUE));
	for (const char* name : { "Item.TXT", "moved", "copy", "setup.ini" })
		CHECK(DeleteFileA((root + "\\Data\\" + name).c_str()));
	CHECK(RemoveDirectoryA((root + "\\data").c_str()));
	CHECK(RemoveDirectoryA(root.c_str()));
}

static void TestCodePages()
{
	// UTF-8: a, a-umlaut, euro, emoji (code points: wchar_t is 32 bit here)
	const char* utf8 = "a\xC3\xA4\xE2\x82\xAC\xF0\x9F\x98\x80";
	wchar_t w[16] = {};
	CHECK(MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w, 16) == 5);
	CHECK(w[0] == L'a' && w[1] == 0xE4 && w[2] == 0x20AC && w[3] == 0x1F600 && w[4] == 0);
	char back[32] = {};
	CHECK(WideCharToMultiByte(CP_UTF8, 0, w, -1, back, sizeof(back), nullptr, nullptr) == 11 && strcmp(back, utf8) == 0);
	CHECK(MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0) == 5);

	// Korean (949): U+AC00 is B0 A1
	const char kr[] = "\xB0\xA1" "a";
	CHECK(MultiByteToWideChar(949, 0, kr, 3, w, 16) == 2 && w[0] == 0xAC00 && w[1] == L'a');
	BOOL used = FALSE;
	CHECK(WideCharToMultiByte(949, 0, w, 2, back, sizeof(back), nullptr, &used) == 3 && memcmp(back, kr, 3) == 0 && !used);
	const wchar_t notKorean[] = { 0x0E01, 0 };	// Thai letter: not in 949
	CHECK(WideCharToMultiByte(949, 0, notKorean, 1, back, sizeof(back), nullptr, &used) == 1 && back[0] == '?' && used);
	// Western (1252): euro sign is 0x80
	const wchar_t euro[] = { 0x20AC };
	CHECK(WideCharToMultiByte(1252, 0, euro, 1, back, sizeof(back), nullptr, nullptr) == 1 && (unsigned char)back[0] == 0x80);

	// DBCS steps
	CHECK(CharNextExA(949, kr, 0) == kr + 2);
	CHECK(CharPrevExA(949, kr, kr + 2, 0) == kr);
	CHECK(CharNextExA(CP_UTF8, utf8 + 1, 0) == utf8 + 3);
	CHECK(CharPrevExA(CP_UTF8, utf8, utf8 + 6, 0) == utf8 + 3);
}

// Every letter a language needs must survive typed (Unicode) -> folded ->
// language code page -> back, as it does on the way chat/whisper/guild names go.
static void TestLanguageAlphabets()
{
	struct Lang { const char* code; unsigned cp; const wchar_t* text; };
	static const Lang langs[] = {
		{ "pl", 1250, L"\u0105\u0107\u0119\u0142\u0144\u00F3\u015B\u017A\u017C\u0104\u0106\u0118\u0141\u0143\u00D3\u015A\u0179\u017B\u20AC\u201E\u201D\u00AB\u00BB" },
		{ "en", 1252, L"\u20AC\u201C\u201D\u2018\u2019\u00A3\u2026\u2013" },
		{ "de", 1252, L"\u00E4\u00F6\u00FC\u00DF\u00C4\u00D6\u00DC\u20AC\u201E\u201C\u00AB\u00BB" },
		{ "fr", 1252, L"\u00E9\u00E8\u00EA\u00EB\u00E0\u00E2\u00E7\u00EE\u00EF\u00F4\u00F9\u00FB\u00FC\u00FF\u0153\u00E6\u00C9\u00C8\u00C0\u00C7\u0152\u00C6\u20AC\u00AB\u00BB" },
		{ "pt", 1252, L"\u00E3\u00F5\u00E1\u00E9\u00ED\u00F3\u00FA\u00E2\u00EA\u00F4\u00E0\u00E7\u00C3\u00D5\u00C7\u20AC\u00AB\u00BB" },
		{ "ro", 1250, L"\u0103\u00E2\u00EE\u015F\u0163\u0102\u00C2\u00CE\u015E\u0162\u201E\u201D" },
		{ "tr", 1254, L"\u011F\u0131\u0130\u015F\u00E7\u00F6\u00FC\u011E\u015E\u00C7\u00D6\u00DC" },
		{ "es", 1252, L"\u00E1\u00E9\u00ED\u00F3\u00FA\u00F1\u00FC\u00C1\u00D1\u00BF\u00A1\u20AC\u00AB\u00BB" },
		{ "it", 1252, L"\u00E0\u00E8\u00E9\u00EC\u00F2\u00F9\u00C0\u00C8\u20AC\u00AB\u00BB" },
		{ "hu", 1250, L"\u00E1\u00E9\u00ED\u00F3\u00F6\u0151\u00FA\u00FC\u0171\u00C1\u00C9\u00CD\u00D3\u00D6\u0150\u00DA\u00DC\u0170\u201E\u201D" },
		{ "nl", 1252, L"\u00E9\u00EB\u00EF\u00F6\u00FC\u00E1\u00E8\u20AC" },
		{ "cs", 1250, L"\u00E1\u010D\u010F\u00E9\u011B\u00ED\u0148\u00F3\u0159\u0161\u0165\u00FA\u016F\u00FD\u017E\u010C\u010E\u011A\u0147\u0158\u0160\u0164\u016E\u017D\u201E\u201C" },
		{ "el", 1253, L"\u03B1\u03B2\u03B3\u03C9\u03C2\u0391\u03A9\u03AC\u03AD\u03AE\u03AF\u03CC\u03CD\u03CE\u0386\u0388\u0389\u038A\u038C\u038E\u038F\u03CA\u03CB\u0390\u03B0\u20AC" },
		{ "ru", 1251, L"\u0430\u0431\u0432\u044F\u0451\u0410\u042F\u0401\u044A\u044B\u044C\u044D\u044E\u20AC\u00AB\u00BB\u201E\u201C" },
		{ "da", 1252, L"\u00E6\u00F8\u00E5\u00C6\u00D8\u00C5\u00E9\u20AC" },
		{ "ar", 1256, L"\u0627\u0628\u062A\u062B\u062C\u062D\u062E\u062F\u0630\u0631\u0632\u0633\u0634\u0635\u0636\u0637\u0638\u0639\u063A\u0641\u0642\u0643\u0644\u0645\u0646\u0647\u0648\u064A\u0629\u0621\u0622\u0623\u0624\u0625\u0626\u0649\u061F\u060C\u20AC" },
		{ "ko", 949, L"\uD55C\uAD6D\uC5B4\uAC00\uB098\uB2E4\uD799\uAC01" },
	};
	for (const Lang& l : langs)
	{
		std::wstring in;
		for (const wchar_t* c = l.text; *c; ++c)
			in.push_back(*c);
		char bytes[512] = {};
		BOOL used = FALSE;
		const int n = WideCharToMultiByte(l.cp, 0, in.c_str(), int(in.size()), bytes, sizeof(bytes), nullptr, &used);
		wchar_t back[256] = {};
		const int m = n > 0 ? MultiByteToWideChar(l.cp, 0, bytes, n, back, 256) : 0;
		bool ok = n > 0 && !used && m == int(in.size()) && std::wstring(back, m) == in;
		if (!ok)
			fprintf(stderr, "alphabet %s (cp %u) failed (used default char %d)\n", l.code, l.cp, int(used));
		CHECK(ok);
	}
#ifdef M2_WINCOMPAT_TEST_CHARSET_FOLD
	// Romanian comma-below letters are missing in 1250 and 1254; folded they must encode without a default char.
	static const wchar_t commaBelow[] = L"\u0218\u0219\u021A\u021B";
	for (unsigned cp : { 1250u, 1254u })
	{
		std::wstring in;
		for (const wchar_t* c = commaBelow; *c; ++c)
		{
			if (cp == 1254 && (*c == 0x021A || *c == 0x021B))
				continue;
			in.push_back(wchar_t(ClientCharsetFold(unsigned(*c), cp)));
		}
		char bytes[16] = {};
		BOOL used = FALSE;
		const int n = WideCharToMultiByte(cp, 0, in.c_str(), int(in.size()), bytes, sizeof(bytes), nullptr, &used);
		CHECK(n == int(in.size()) && !used);
	}
#endif
}

int main()
{
	const std::string root = MakeTempDir();
	CHECK(!root.empty());
	if (!root.empty())
		TestFiles(root);
	TestCodePages();
	TestLanguageAlphabets();
	if (g_failed)
	{
		fprintf(stderr, "wincompat: %d check(s) failed\n", g_failed);
		return 1;
	}
	printf("wincompat ok\n");
	return 0;
}
