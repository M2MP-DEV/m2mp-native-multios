// SPDX-License-Identifier: MIT
// POSIX backend of the Windows compatibility layer (Linux, macOS): file API,
// code pages, DBCS character steps. See WinCompat.h; only built on non-Windows.
#include "WinCompat.h"

#include <dirent.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <iconv.h>
#include <sys/mman.h>

#include <map>
#include <mutex>
#include <vector>

#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

namespace
{
	enum class Kind { File, Mapping, Find };

	struct CompatHandle
	{
		Kind kind;
		int fd = -1;
		uint64_t size = 0;			// Mapping: bytes of the mapping
		bool writable = false;
		DIR* dir = nullptr;			// Find
		std::string dirPath, pattern;
	};

	CompatHandle* AsHandle(HANDLE h, Kind kind)
	{
		if (!h || h == INVALID_HANDLE_VALUE)
			return nullptr;
		auto* c = static_cast<CompatHandle*>(h);
		return c->kind == kind ? c : nullptr;
	}

	bool Exists(const std::string& p)
	{
		struct stat st;
		return stat(p.c_str(), &st) == 0;
	}

	FILETIME ToFileTime(time_t t)
	{
		const uint64_t v = (uint64_t(t) + 11644473600ull) * 10000000ull;	// 100 ns since 1601
		FILETIME ft;
		ft.dwLowDateTime = DWORD(v);
		ft.dwHighDateTime = DWORD(v >> 32);
		return ft;
	}

	bool FillFindData(const std::string& dir, const char* name, LPWIN32_FIND_DATAA data)
	{
		memset(data, 0, sizeof(*data));
		snprintf(data->cFileName, sizeof(data->cFileName), "%s", name);
		struct stat st;
		if (stat((dir + "/" + name).c_str(), &st) != 0)
			return true;	// vanished meanwhile: name only
		data->dwFileAttributes = S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
		if (!(st.st_mode & S_IWUSR))
			data->dwFileAttributes |= FILE_ATTRIBUTE_READONLY;
		data->nFileSizeLow = DWORD(uint64_t(st.st_size));
		data->nFileSizeHigh = DWORD(uint64_t(st.st_size) >> 32);
		data->ftLastWriteTime = ToFileTime(st.st_mtime);
		data->ftLastAccessTime = ToFileTime(st.st_atime);
		data->ftCreationTime = data->ftLastWriteTime;
		return true;
	}

	bool NextMatch(CompatHandle* c, LPWIN32_FIND_DATAA data)
	{
		while (dirent* e = readdir(c->dir))
		{
			if (fnmatch(c->pattern.c_str(), e->d_name, FNM_CASEFOLD) == 0)
				return FillFindData(c->dirPath, e->d_name, data);
		}
		errno = ERROR_NO_MORE_ITEMS;
		return false;
	}

	// views of MapViewOfFile: base address and length for munmap
	std::mutex g_viewLock;
	std::map<const void*, std::pair<void*, size_t>> g_views;
}

std::string M2CompatPath(const char* path)
{
	std::string s = path ? path : "";
	for (auto& ch : s)
		if (ch == '\\')
			ch = '/';
	if (s.empty() || Exists(s))
		return s;

	// resolve part by part, ignoring case where the exact name is missing
	std::string out = s[0] == '/' ? "/" : "";
	size_t pos = s[0] == '/' ? 1 : 0;
	while (pos <= s.size())
	{
		size_t end = s.find('/', pos);
		if (end == std::string::npos)
			end = s.size();
		const std::string part = s.substr(pos, end - pos);
		pos = end + 1;
		if (part.empty())
			continue;
		std::string next = out.empty() || out.back() == '/' ? out + part : out + "/" + part;
		if (!Exists(next))
		{
			if (DIR* d = opendir(out.empty() ? "." : out.c_str()))
			{
				while (dirent* e = readdir(d))
				{
					if (strcasecmp(e->d_name, part.c_str()) == 0)
					{
						next = out.empty() || out.back() == '/' ? out + e->d_name : out + "/" + e->d_name;
						break;
					}
				}
				closedir(d);
			}
			if (!Exists(next))	// not there: keep the rest as written (new files)
				return end >= s.size() ? next : next + s.substr(end);
		}
		out = next;
	}
	return out;
}

// ---------------------------------------------------------------- files
HANDLE CreateFileA(LPCSTR name, DWORD access, DWORD, LPSECURITY_ATTRIBUTES, DWORD disposition, DWORD, HANDLE)
{
	int flags = (access & GENERIC_WRITE) ? ((access & GENERIC_READ) ? O_RDWR : O_WRONLY) : O_RDONLY;
	switch (disposition)
	{
		case CREATE_NEW: flags |= O_CREAT | O_EXCL; break;
		case CREATE_ALWAYS: flags |= O_CREAT | O_TRUNC; break;
		case OPEN_ALWAYS: flags |= O_CREAT; break;
		case TRUNCATE_EXISTING: flags |= O_TRUNC; break;
		default: break;
	}
	const int fd = open(M2CompatPath(name).c_str(), flags | O_CLOEXEC, 0644);
	if (fd < 0)
		return INVALID_HANDLE_VALUE;
	auto* c = new CompatHandle{ Kind::File };
	c->fd = fd;
	c->writable = (access & GENERIC_WRITE) != 0;
	return c;
}

BOOL ReadFile(HANDLE h, LPVOID buf, DWORD n, LPDWORD read, LPOVERLAPPED)
{
	if (read)
		*read = 0;
	auto* c = AsHandle(h, Kind::File);
	if (!c)
		return FALSE;
	size_t done = 0;
	while (done < n)
	{
		const ssize_t r = ::read(c->fd, static_cast<char*>(buf) + done, n - done);
		if (r < 0 && errno == EINTR)
			continue;
		if (r < 0)
			return FALSE;
		if (r == 0)
			break;
		done += size_t(r);
	}
	if (read)
		*read = DWORD(done);
	return TRUE;
}

BOOL WriteFile(HANDLE h, LPCVOID buf, DWORD n, LPDWORD written, LPOVERLAPPED)
{
	if (written)
		*written = 0;
	auto* c = AsHandle(h, Kind::File);
	if (!c)
		return FALSE;
	size_t done = 0;
	while (done < n)
	{
		const ssize_t r = ::write(c->fd, static_cast<const char*>(buf) + done, n - done);
		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			return FALSE;
		done += size_t(r);
	}
	if (written)
		*written = DWORD(done);
	return TRUE;
}

DWORD SetFilePointer(HANDLE h, LONG distance, PLONG distanceHigh, DWORD method)
{
	auto* c = AsHandle(h, Kind::File);
	if (!c)
		return INVALID_SET_FILE_POINTER;
	const int64_t off = distanceHigh ? int64_t((uint64_t(uint32_t(*distanceHigh)) << 32) | uint32_t(distance)) : int64_t(distance);
	const int whence = method == FILE_END ? SEEK_END : method == FILE_CURRENT ? SEEK_CUR : SEEK_SET;
	const off_t r = lseek(c->fd, off_t(off), whence);
	if (r < 0)
		return INVALID_SET_FILE_POINTER;
	if (distanceHigh)
		*distanceHigh = LONG(uint64_t(r) >> 32);
	return DWORD(uint64_t(r));
}

DWORD GetFileSize(HANDLE h, LPDWORD high)
{
	auto* c = AsHandle(h, Kind::File);
	struct stat st;
	if (!c || fstat(c->fd, &st) != 0)
		return INVALID_FILE_SIZE;
	if (high)
		*high = DWORD(uint64_t(st.st_size) >> 32);
	return DWORD(uint64_t(st.st_size));
}

BOOL FlushFileBuffers(HANDLE h)
{
	auto* c = AsHandle(h, Kind::File);
	return c && fsync(c->fd) == 0;
}

BOOL CloseHandle(HANDLE h)
{
	if (!h || h == INVALID_HANDLE_VALUE)
		return FALSE;
	auto* c = static_cast<CompatHandle*>(h);
	if (c->fd >= 0)
		close(c->fd);
	if (c->dir)
		closedir(c->dir);
	delete c;
	return TRUE;
}

// ---------------------------------------------------------------- mapped files
HANDLE CreateFileMappingA(HANDLE file, LPSECURITY_ATTRIBUTES, DWORD protect, DWORD sizeHigh, DWORD sizeLow, LPCSTR)
{
	auto* f = AsHandle(file, Kind::File);
	if (!f)
		return nullptr;
	uint64_t size = (uint64_t(sizeHigh) << 32) | sizeLow;
	if (!size)
	{
		struct stat st;
		if (fstat(f->fd, &st) != 0)
			return nullptr;
		size = uint64_t(st.st_size);
	}
	if (!size)
		return nullptr;	// like Windows: an empty file cannot be mapped
	const int fd = dup(f->fd);
	if (fd < 0)
		return nullptr;
	auto* c = new CompatHandle{ Kind::Mapping };
	c->fd = fd;
	c->size = size;
	c->writable = protect == PAGE_READWRITE;
	return c;
}

LPVOID MapViewOfFile(HANDLE mapping, DWORD access, DWORD offsetHigh, DWORD offsetLow, SIZE_T bytes)
{
	auto* c = AsHandle(mapping, Kind::Mapping);
	if (!c)
		return nullptr;
	const uint64_t off = (uint64_t(offsetHigh) << 32) | offsetLow;
	if (off >= c->size)
		return nullptr;
	const size_t len = bytes ? bytes : size_t(c->size - off);
	const uint64_t page = uint64_t(sysconf(_SC_PAGESIZE));
	const uint64_t base = off - off % page;		// mmap wants page alignment
	const size_t mapLen = len + size_t(off - base);
	const int prot = (access & FILE_MAP_WRITE) && c->writable ? PROT_READ | PROT_WRITE : PROT_READ;
	void* p = mmap(nullptr, mapLen, prot, MAP_SHARED, c->fd, off_t(base));
	if (p == MAP_FAILED)
		return nullptr;
	void* view = static_cast<char*>(p) + (off - base);
	std::lock_guard<std::mutex> lock(g_viewLock);
	g_views[view] = { p, mapLen };
	return view;
}

BOOL UnmapViewOfFile(LPCVOID view)
{
	std::lock_guard<std::mutex> lock(g_viewLock);
	auto it = g_views.find(view);
	if (it == g_views.end())
		return FALSE;
	munmap(it->second.first, it->second.second);
	g_views.erase(it);
	return TRUE;
}

// ---------------------------------------------------------------- directories
HANDLE FindFirstFileA(LPCSTR pattern, LPWIN32_FIND_DATAA data)
{
	std::string p = pattern ? pattern : "";
	for (auto& ch : p)
		if (ch == '\\')
			ch = '/';
	const size_t slash = p.find_last_of('/');
	std::string dir = slash == std::string::npos ? "." : p.substr(0, slash);
	std::string name = slash == std::string::npos ? p : p.substr(slash + 1);
	if (dir.empty())
		dir = "/";
	if (name == "*.*")
		name = "*";	// Windows: also names without a dot
	auto* c = new CompatHandle{ Kind::Find };
	c->dirPath = M2CompatPath(dir.c_str());
	c->pattern = name;
	c->dir = opendir(c->dirPath.c_str());
	if (!c->dir || !NextMatch(c, data))
	{
		CloseHandle(c);
		errno = ERROR_FILE_NOT_FOUND;
		return INVALID_HANDLE_VALUE;
	}
	return c;
}

BOOL FindNextFileA(HANDLE h, LPWIN32_FIND_DATAA data)
{
	auto* c = AsHandle(h, Kind::Find);
	return c && NextMatch(c, data);
}

BOOL FindClose(HANDLE h)
{
	return AsHandle(h, Kind::Find) ? CloseHandle(h) : FALSE;
}

BOOL CreateDirectoryA(LPCSTR path, LPSECURITY_ATTRIBUTES)
{
	if (mkdir(M2CompatPath(path).c_str(), 0755) == 0)
		return TRUE;
	if (errno == EEXIST)
		errno = ERROR_ALREADY_EXISTS;
	return FALSE;
}

BOOL RemoveDirectoryA(LPCSTR path) { return rmdir(M2CompatPath(path).c_str()) == 0; }
BOOL DeleteFileA(LPCSTR path) { return unlink(M2CompatPath(path).c_str()) == 0; }

BOOL MoveFileA(LPCSTR from, LPCSTR to)
{
	const std::string dst = M2CompatPath(to);
	if (Exists(dst))
	{
		errno = ERROR_ALREADY_EXISTS;
		return FALSE;
	}
	return rename(M2CompatPath(from).c_str(), dst.c_str()) == 0;
}

BOOL CopyFileA(LPCSTR from, LPCSTR to, BOOL failIfExists)
{
	const std::string dst = M2CompatPath(to);
	if (failIfExists && Exists(dst))
	{
		errno = ERROR_ALREADY_EXISTS;
		return FALSE;
	}
	FILE* in = fopen(M2CompatPath(from).c_str(), "rb");
	if (!in)
		return FALSE;
	FILE* out = fopen(dst.c_str(), "wb");
	if (!out)
	{
		fclose(in);
		return FALSE;
	}
	char buf[65536];
	size_t n;
	bool ok = true;
	while ((n = fread(buf, 1, sizeof(buf), in)) > 0)
		if (fwrite(buf, 1, n, out) != n)
		{
			ok = false;
			break;
		}
	fclose(in);
	ok = fclose(out) == 0 && ok;
	return ok;
}

DWORD GetFileAttributesA(LPCSTR path)
{
	struct stat st;
	if (stat(M2CompatPath(path).c_str(), &st) != 0)
		return INVALID_FILE_ATTRIBUTES;
	DWORD a = S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
	if (!(st.st_mode & S_IWUSR))
		a |= FILE_ATTRIBUTE_READONLY;
	return a;
}

DWORD GetTempPathA(DWORD n, LPSTR buf)
{
	const char* t = getenv("TMPDIR");
	std::string s = t && *t ? t : "/tmp";
	if (s.back() != '/')
		s += '/';
	if (buf && n > s.size())
		memcpy(buf, s.c_str(), s.size() + 1);
	return DWORD(s.size());
}

UINT GetTempFileNameA(LPCSTR dir, LPCSTR prefix, UINT, LPSTR out)
{
	char tmpl[MAX_PATH];
	snprintf(tmpl, sizeof(tmpl), "%s/%.3sXXXXXX", M2CompatPath(dir).c_str(), prefix ? prefix : "");
	const int fd = mkstemp(tmpl);
	if (fd < 0)
		return 0;
	close(fd);
	snprintf(out, MAX_PATH, "%s", tmpl);
	return 1;
}

DWORD GetCurrentDirectoryA(DWORD n, LPSTR buf)
{
	char tmp[4096];
	if (!getcwd(tmp, sizeof(tmp)))
		return 0;
	const size_t len = strlen(tmp);
	if (buf && n > len)
		memcpy(buf, tmp, len + 1);
	return DWORD(buf && n > len ? len : len + 1);
}

BOOL SetCurrentDirectoryA(LPCSTR path) { return chdir(M2CompatPath(path).c_str()) == 0; }

DWORD GetModuleFileNameA(HINSTANCE, LPSTR buf, DWORD n)
{
	if (!buf || !n)
		return 0;
	char tmp[4096] = {};
#if defined(__APPLE__)
	uint32_t size = sizeof(tmp);
	char raw[4096];
	if (_NSGetExecutablePath(raw, &size) != 0 || !realpath(raw, tmp))
		return 0;
#else
	const ssize_t r = readlink("/proc/self/exe", tmp, sizeof(tmp) - 1);
	if (r <= 0)
		return 0;
	tmp[r] = 0;
#endif
	snprintf(buf, n, "%s", tmp);
	return DWORD(strlen(buf));
}

UINT GetWindowsDirectoryA(LPSTR buf, UINT n)
{
	if (buf && n)
		*buf = 0;
	return 0;
}

DWORD GetPrivateProfileStringA(LPCSTR section, LPCSTR key, LPCSTR def, LPSTR out, DWORD n, LPCSTR file)
{
	std::string value = def ? def : "";
	if (FILE* f = fopen(M2CompatPath(file).c_str(), "rb"))
	{
		char line[1024];
		bool inSection = false;
		while (fgets(line, sizeof(line), f))
		{
			char* s = line;
			while (*s == ' ' || *s == '\t')
				++s;
			char* e = s + strlen(s);
			while (e > s && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t'))
				*--e = 0;
			if (*s == '[')
			{
				char* close = strchr(s, ']');
				if (close)
					*close = 0;
				inSection = section && strcasecmp(s + 1, section) == 0;
				continue;
			}
			char* eq = strchr(s, '=');
			if (!inSection || !eq || !key)
				continue;
			char* k = eq;
			while (k > s && (k[-1] == ' ' || k[-1] == '\t'))
				--k;
			*k = 0;
			if (strcasecmp(s, key) != 0)
				continue;
			char* v = eq + 1;
			while (*v == ' ' || *v == '\t')
				++v;
			value = v;
			break;
		}
		fclose(f);
	}
	if (!out || !n)
		return 0;
	snprintf(out, n, "%s", value.c_str());
	return DWORD(strlen(out));
}

// ---------------------------------------------------------------- code pages
// wchar_t is 32 bit here: wide strings hold code points (UTF-32), not UTF-16.
namespace
{
	iconv_t Converter(UINT codePage, bool toWide)
	{
		thread_local std::map<std::pair<UINT, bool>, iconv_t> cache;
		auto key = std::make_pair(codePage, toWide);
		auto it = cache.find(key);
		if (it != cache.end())
			return it->second;
		char name[16];
		snprintf(name, sizeof(name), "CP%u", codePage);
		iconv_t cd = toWide ? iconv_open("UTF-32LE", name) : iconv_open(name, "UTF-32LE");
		cache[key] = cd;
		return cd;
	}

	void DecodeUtf8(const unsigned char* s, size_t n, std::wstring& out)
	{
		for (size_t i = 0; i < n;)
		{
			const unsigned c = s[i];
			unsigned cp = 0xFFFD, len = 1;
			if (c < 0x80) { cp = c; }
			else if ((c >> 5) == 0x6 && i + 1 < n) { cp = ((c & 0x1F) << 6) | (s[i + 1] & 0x3F); len = 2; }
			else if ((c >> 4) == 0xE && i + 2 < n) { cp = ((c & 0x0F) << 12) | ((s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F); len = 3; }
			else if ((c >> 3) == 0x1E && i + 3 < n) { cp = ((c & 0x07) << 18) | ((s[i + 1] & 0x3F) << 12) | ((s[i + 2] & 0x3F) << 6) | (s[i + 3] & 0x3F); len = 4; }
			out.push_back(wchar_t(cp));
			i += len;
		}
	}

	void EncodeUtf8(const wchar_t* s, size_t n, std::string& out)
	{
		for (size_t i = 0; i < n; ++i)
		{
			const uint32_t cp = uint32_t(s[i]);
			if (cp < 0x80) out.push_back(char(cp));
			else if (cp < 0x800) { out.push_back(char(0xC0 | (cp >> 6))); out.push_back(char(0x80 | (cp & 0x3F))); }
			else if (cp < 0x10000) { out.push_back(char(0xE0 | (cp >> 12))); out.push_back(char(0x80 | ((cp >> 6) & 0x3F))); out.push_back(char(0x80 | (cp & 0x3F))); }
			else { out.push_back(char(0xF0 | (cp >> 18))); out.push_back(char(0x80 | ((cp >> 12) & 0x3F))); out.push_back(char(0x80 | ((cp >> 6) & 0x3F))); out.push_back(char(0x80 | (cp & 0x3F))); }
		}
	}

	// CP_ACP has no meaning here: the system's code page is UTF-8
	bool IsUtf8(UINT cp) { return cp == CP_UTF8 || cp == CP_ACP; }
}

int MultiByteToWideChar(UINT codePage, DWORD, LPCSTR src, int srcLen, LPWSTR dst, int dstLen)
{
	if (!src)
		return 0;
	const size_t n = srcLen < 0 ? strlen(src) + 1 : size_t(srcLen);
	std::wstring w;
	if (IsUtf8(codePage))
		DecodeUtf8(reinterpret_cast<const unsigned char*>(src), n, w);
	else
	{
		iconv_t cd = Converter(codePage, true);
		if (cd == (iconv_t)-1)
		{
			for (size_t i = 0; i < n; ++i)	// unknown code page: bytes as Latin-1
				w.push_back(wchar_t(static_cast<unsigned char>(src[i])));
		}
		else
		{
			std::vector<char> buf((n + 1) * 4);
			char* in = const_cast<char*>(src);
			size_t inLeft = n, outLeft = buf.size();
			char* outp = buf.data();
			iconv(cd, nullptr, nullptr, nullptr, nullptr);
			while (inLeft && iconv(cd, &in, &inLeft, &outp, &outLeft) == size_t(-1))
			{
				if (errno != EILSEQ && errno != EINVAL)
					break;
				const uint32_t bad = 0xFFFD;	// invalid byte: replacement character
				memcpy(outp, &bad, 4);
				outp += 4; outLeft -= 4; ++in; --inLeft;
			}
			const size_t chars = size_t(outp - buf.data()) / 4;
			w.resize(chars);
			memcpy(&w[0], buf.data(), chars * 4);
		}
	}
	if (!dstLen)
		return int(w.size());
	if (int(w.size()) > dstLen)
	{
		errno = ERROR_INSUFFICIENT_BUFFER;
		return 0;
	}
	memcpy(dst, w.data(), w.size() * sizeof(wchar_t));
	return int(w.size());
}

int WideCharToMultiByte(UINT codePage, DWORD, LPCWSTR src, int srcLen, LPSTR dst, int dstLen, LPCSTR defChar, LPBOOL usedDefChar)
{
	if (!src)
		return 0;
	const size_t n = srcLen < 0 ? wcslen(src) + 1 : size_t(srcLen);
	std::string s;
	if (usedDefChar)
		*usedDefChar = FALSE;
	if (IsUtf8(codePage))
		EncodeUtf8(src, n, s);
	else
	{
		iconv_t cd = Converter(codePage, false);
		const char fallback = defChar && *defChar ? *defChar : '?';
		if (cd == (iconv_t)-1)
		{
			for (size_t i = 0; i < n; ++i)
				s.push_back(uint32_t(src[i]) < 0x100 ? char(src[i]) : fallback);
		}
		else
		{
			std::vector<char> buf(n * 4 + 4);
			char* in = reinterpret_cast<char*>(const_cast<wchar_t*>(src));
			size_t inLeft = n * 4, outLeft = buf.size();
			char* outp = buf.data();
			iconv(cd, nullptr, nullptr, nullptr, nullptr);
			while (inLeft && iconv(cd, &in, &inLeft, &outp, &outLeft) == size_t(-1))
			{
				if (errno != EILSEQ || !outLeft)
					break;
				*outp++ = fallback; --outLeft;	// no such character in this code page
				in += 4; inLeft -= 4;
				if (usedDefChar)
					*usedDefChar = TRUE;
			}
			s.assign(buf.data(), size_t(outp - buf.data()));
		}
	}
	if (!dstLen)
		return int(s.size());
	if (int(s.size()) > dstLen)
	{
		errno = ERROR_INSUFFICIENT_BUFFER;
		return 0;
	}
	memcpy(dst, s.data(), s.size());
	return int(s.size());
}

// ---------------------------------------------------------------- DBCS steps
BOOL IsDBCSLeadByteEx(UINT codePage, BYTE c)
{
	switch (codePage)
	{
		case 932: return (c >= 0x81 && c <= 0x9F) || (c >= 0xE0 && c <= 0xFC);
		case 936: case 949: case 950: return c >= 0x81 && c <= 0xFE;
		default: return FALSE;
	}
}

LPSTR CharNextExA(WORD codePage, LPCSTR p, DWORD)
{
	if (!p || !*p)
		return const_cast<LPSTR>(p);
	if (IsUtf8(codePage))
	{
		++p;
		while ((static_cast<unsigned char>(*p) & 0xC0) == 0x80)
			++p;
		return const_cast<LPSTR>(p);
	}
	if (IsDBCSLeadByteEx(codePage, BYTE(*p)) && p[1])
		return const_cast<LPSTR>(p + 2);
	return const_cast<LPSTR>(p + 1);
}

LPSTR CharPrevExA(WORD codePage, LPCSTR start, LPCSTR p, DWORD)
{
	if (!start || !p || p <= start)
		return const_cast<LPSTR>(start);
	if (IsUtf8(codePage))
	{
		--p;
		while (p > start && (static_cast<unsigned char>(*p) & 0xC0) == 0x80)
			--p;
		return const_cast<LPSTR>(p);
	}
	LPCSTR prev = start;	// DBCS: walk from the start, lead bytes are ambiguous backwards
	for (LPCSTR q = start; q < p; q = CharNextExA(codePage, q, 0))
		prev = q;
	return const_cast<LPSTR>(prev);
}

// ---------------------------------------------------------------- misc
char* _ecvt(double v, int digits, int* decpt, int* sign)
{
	thread_local char out[350];
	if (digits < 1)
		digits = 1;
	if (digits > 300)
		digits = 300;
	*sign = v < 0;
	if (v == 0)
	{
		memset(out, '0', size_t(digits));
		out[digits] = 0;
		*decpt = 0;
		return out;
	}
	char tmp[400];
	snprintf(tmp, sizeof(tmp), "%.*e", digits - 1, v < 0 ? -v : v);	// d.ddde+XX
	int o = 0;
	const char* p = tmp;
	for (; *p && *p != 'e'; ++p)
		if (*p >= '0' && *p <= '9')
			out[o++] = *p;
	out[o] = 0;
	*decpt = (*p == 'e' ? atoi(p + 1) : 0) + 1;
	return out;
}

int MessageBoxA(HWND, LPCSTR text, LPCSTR caption, UINT)
{
	fprintf(stderr, "[%s] %s\n", caption ? caption : "", text ? text : "");
	return IDOK;
}
