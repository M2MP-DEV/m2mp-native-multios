// SPDX-License-Identifier: MIT
#pragma once
// Windows compatibility for building the client on Linux and macOS.
//
// A transition aid:
// the legacy code base is written against <windows.h>. On other systems this
// header gives it the Windows base types, COM macros and the MSVC CRT names,
// so the code compiles unchanged while the real work moves behind the
// platform layer (Platform/Platform.h) and the RHI. Nothing here talks to an
// operating system beyond trivial POSIX equivalents.
//
// Only on the include path for non-Windows builds (Platform/Compat/include,
// see CMakeLists.txt). Type widths follow Windows (LLP64), not LP64: DWORD,
// LONG and ULONG stay 32 bit, so packets and file formats keep their layout.
#if defined(_WIN32)
#error "WinCompat.h is for non-Windows builds only"
#endif
#define M2N_WINCOMPAT_H

// C headers: some legacy .c files include <windows.h> too
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <strings.h>
#include <alloca.h>
#include "sal.h"
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>

// ---------------------------------------------------------------- keywords
#ifndef __forceinline
#define __forceinline inline __attribute__((always_inline))
#endif
#define __stdcall
#define __cdecl
#define __fastcall
#define __thiscall
#define WINAPI
#define WINAPIV
#define APIENTRY
#define CALLBACK
#define PASCAL
#define FAR
#define NEAR
#define far
#define near
#define CONST const
#define IN
#define OUT
#define OPTIONAL
#define UNALIGNED
#define DECLSPEC_IMPORT
#define DECLSPEC_NOVTABLE
#define DECLSPEC_UUID(x)
#define DECLSPEC_SELECTANY __attribute__((weak))
#define __declspec(x)
#define UNREFERENCED_PARAMETER(p) ((void)(p))
// with -fms-extensions (_MSC_EXTENSIONS) clang knows these as keywords; GCC has no __is_identifier
#ifdef __is_identifier
#define M2N_IS_IDENTIFIER(x) __is_identifier(x)
#else
#define M2N_IS_IDENTIFIER(x) 1
#endif
#if M2N_IS_IDENTIFIER(__int64)
typedef long long __int64;
#endif
#if M2N_IS_IDENTIFIER(__int32)
typedef int __int32;
typedef short __int16;
typedef char __int8;
#endif
#define WINVER 0x0601
#define _WIN32_WINNT 0x0601
#define HMONITOR_DECLARED  /* d3d9.h: HMONITOR comes from here */

// ---------------------------------------------------------------- base types
typedef int BOOL;
typedef unsigned char BYTE;
typedef unsigned short WORD;
typedef uint32_t DWORD;
typedef int32_t LONG;
typedef uint32_t ULONG;
typedef int INT;
typedef unsigned int UINT;
typedef short SHORT;
typedef unsigned short USHORT;
typedef char CHAR;
typedef unsigned char UCHAR;
typedef float FLOAT;
typedef double DOUBLE;
typedef void VOID;
typedef BYTE BOOLEAN;
typedef int64_t LONGLONG;
typedef uint64_t ULONGLONG;
typedef uint64_t DWORD64;
typedef uint64_t DWORDLONG;
typedef uint32_t DWORD32;
typedef int32_t INT32;
#define _BASETSD_H_	// libjpeg: INT32 is defined (as in basetsd.h)
typedef uint32_t UINT32;
typedef int64_t INT64;
typedef uint64_t UINT64;
typedef int16_t INT16;
typedef uint16_t UINT16;
typedef int8_t INT8;
typedef uint8_t UINT8;
typedef intptr_t INT_PTR;
typedef uintptr_t UINT_PTR;
typedef intptr_t LONG_PTR;
typedef uintptr_t ULONG_PTR;
typedef uintptr_t DWORD_PTR;
typedef size_t SIZE_T;
typedef intptr_t SSIZE_T;
typedef wchar_t WCHAR;
typedef WCHAR TCHAR_W;
typedef char TCHAR;
typedef DWORD COLORREF;
typedef WORD ATOM;
typedef WORD LANGID;
typedef DWORD LCID;
typedef UINT_PTR WPARAM;
typedef LONG_PTR LPARAM;
typedef LONG_PTR LRESULT;
typedef int32_t HRESULT;

typedef BOOL* PBOOL, *LPBOOL;
typedef BYTE* PBYTE, *LPBYTE;
typedef WORD* PWORD, *LPWORD;
typedef DWORD* PDWORD, *LPDWORD;
typedef LONG* PLONG, *LPLONG;
typedef ULONG* PULONG;
typedef INT* PINT, *LPINT;
typedef UINT* PUINT, *LPUINT;
typedef FLOAT* PFLOAT;
typedef void* PVOID, *LPVOID;
typedef const void* LPCVOID;
typedef CHAR* PCHAR, *LPCH, *PCH, *LPSTR, *PSTR, *NPSTR;
typedef const CHAR* LPCCH, *PCCH, *LPCSTR, *PCSTR;
typedef WCHAR* PWCHAR, *LPWCH, *PWCH, *LPWSTR, *PWSTR;
typedef const WCHAR* LPCWCH, *PCWCH, *LPCWSTR, *PCWSTR;
typedef TCHAR* LPTSTR, *PTSTR;
typedef const TCHAR* LPCTSTR, *PCTSTR;
typedef SIZE_T* PSIZE_T;
typedef ULONG_PTR* PULONG_PTR;
typedef DWORD_PTR* PDWORD_PTR;

#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif
#ifndef NULL
#define NULL nullptr
#endif
#ifndef MAX_PATH
#define MAX_PATH 260
#endif
#define _MAX_PATH MAX_PATH
#define _MAX_FNAME 256
#define _MAX_EXT 256
#define _MAX_DIR 256
#define _MAX_DRIVE 3
#define INFINITE 0xFFFFFFFFu
#define CP_ACP 0
#define CP_UTF8 65001
#define _T(x) x
#define TEXT(x) x
#define __T(x) x

#define MAKEWORD(a, b) ((WORD)(((BYTE)(((DWORD_PTR)(a)) & 0xff)) | ((WORD)((BYTE)(((DWORD_PTR)(b)) & 0xff))) << 8))
#define MAKELONG(a, b) ((LONG)(((WORD)(((DWORD_PTR)(a)) & 0xffff)) | ((DWORD)((WORD)(((DWORD_PTR)(b)) & 0xffff))) << 16))
#define LOWORD(l) ((WORD)(((DWORD_PTR)(l)) & 0xffff))
#define HIWORD(l) ((WORD)((((DWORD_PTR)(l)) >> 16) & 0xffff))
#define LOBYTE(w) ((BYTE)(((DWORD_PTR)(w)) & 0xff))
#define HIBYTE(w) ((BYTE)((((DWORD_PTR)(w)) >> 8) & 0xff))
#define GET_X_LPARAM(lp) ((int)(signed short)((lp) & 0xffff))
#define GET_Y_LPARAM(lp) ((int)(signed short)(((lp) >> 16) & 0xffff))
#define RGB(r, g, b) ((COLORREF)((DWORD)((r) & 0xff) | ((DWORD)((g) & 0xff) << 8) | ((DWORD)((b) & 0xff) << 16)))
#define GetRValue(rgb) ((BYTE)((rgb) & 0xff))
#define GetGValue(rgb) ((BYTE)(((rgb) >> 8) & 0xff))
#define GetBValue(rgb) ((BYTE)(((rgb) >> 16) & 0xff))

// Windows' min/max macros: the legacy code calls them unqualified, also with
// mixed types (int and DWORD). Macros would break the C++ standard headers
// (libstdc++ and libc++ call std::min themselves), so these are templates.
#ifdef __cplusplus
#include <type_traits>
template <class A, class B> constexpr std::common_type_t<A, B> max(A a, B b) { return a > b ? a : b; }
template <class A, class B> constexpr std::common_type_t<A, B> min(A a, B b) { return a < b ? a : b; }
#endif

// ---------------------------------------------------------------- handles
#define DECLARE_HANDLE(name) struct name##__ { int unused; }; typedef struct name##__* name
typedef void* HANDLE;
typedef HANDLE* PHANDLE, *LPHANDLE;
DECLARE_HANDLE(HWND);
DECLARE_HANDLE(HINSTANCE);
DECLARE_HANDLE(HDC);
DECLARE_HANDLE(HGLRC);
DECLARE_HANDLE(HFONT);
DECLARE_HANDLE(HBITMAP);
DECLARE_HANDLE(HBRUSH);
DECLARE_HANDLE(HPEN);
DECLARE_HANDLE(HICON);
DECLARE_HANDLE(HMENU);
DECLARE_HANDLE(HKEY);
DECLARE_HANDLE(HMONITOR);
DECLARE_HANDLE(HRGN);
DECLARE_HANDLE(HPALETTE);
DECLARE_HANDLE(HGDIOBJ__);
DECLARE_HANDLE(HKL);
DECLARE_HANDLE(HIMC);
DECLARE_HANDLE(HRSRC);
DECLARE_HANDLE(HDROP);
typedef HICON HCURSOR;
typedef HINSTANCE HMODULE;
typedef void* HGDIOBJ;
typedef void* HGLOBAL;
typedef void* HLOCAL;
typedef HKEY* PHKEY;
typedef void* FARPROC;
#define INVALID_HANDLE_VALUE ((HANDLE)(LONG_PTR)-1)

// ---------------------------------------------------------------- structs
typedef struct tagRECT { LONG left, top, right, bottom; } RECT, *PRECT, *LPRECT;
typedef const RECT* LPCRECT;
typedef struct tagPOINT { LONG x, y; } POINT, *PPOINT, *LPPOINT;
typedef struct tagSIZE { LONG cx, cy; } SIZE, *PSIZE, *LPSIZE;
typedef struct tagPOINTS { SHORT x, y; } POINTS;
typedef struct _RECTL { LONG left, top, right, bottom; } RECTL;
typedef union _LARGE_INTEGER {
	struct { DWORD LowPart; LONG HighPart; };
	struct { DWORD LowPart; LONG HighPart; } u;
	LONGLONG QuadPart;
} LARGE_INTEGER, *PLARGE_INTEGER;
typedef union _ULARGE_INTEGER {
	struct { DWORD LowPart; DWORD HighPart; };
	struct { DWORD LowPart; DWORD HighPart; } u;
	ULONGLONG QuadPart;
} ULARGE_INTEGER, *PULARGE_INTEGER;
typedef struct _LUID { DWORD LowPart; LONG HighPart; } LUID, *PLUID;
typedef struct _FILETIME { DWORD dwLowDateTime, dwHighDateTime; } FILETIME, *PFILETIME, *LPFILETIME;
typedef struct _SYSTEMTIME {
	WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds;
} SYSTEMTIME, *PSYSTEMTIME, *LPSYSTEMTIME;
typedef struct tagPALETTEENTRY { BYTE peRed, peGreen, peBlue, peFlags; } PALETTEENTRY, *PPALETTEENTRY, *LPPALETTEENTRY;
typedef struct _RGNDATAHEADER { DWORD dwSize, iType, nCount, nRgnSize; RECT rcBound; } RGNDATAHEADER;
typedef struct _RGNDATA { RGNDATAHEADER rdh; char Buffer[1]; } RGNDATA, *PRGNDATA, *LPRGNDATA;
typedef struct tagMSG { HWND hwnd; UINT message; WPARAM wParam; LPARAM lParam; DWORD time; POINT pt; } MSG, *LPMSG;
typedef struct _SECURITY_ATTRIBUTES { DWORD nLength; LPVOID lpSecurityDescriptor; BOOL bInheritHandle; } SECURITY_ATTRIBUTES, *LPSECURITY_ATTRIBUTES;
typedef struct _OVERLAPPED { ULONG_PTR Internal, InternalHigh; DWORD Offset, OffsetHigh; HANDLE hEvent; } OVERLAPPED, *LPOVERLAPPED;
typedef struct _RTL_CRITICAL_SECTION { void* impl; } CRITICAL_SECTION, *LPCRITICAL_SECTION;

// GDI structs that D3DX (ID3DXFont) and the old text code name
#define LF_FACESIZE 32
typedef struct tagLOGFONTA {
	LONG lfHeight, lfWidth, lfEscapement, lfOrientation, lfWeight;
	BYTE lfItalic, lfUnderline, lfStrikeOut, lfCharSet, lfOutPrecision, lfClipPrecision, lfQuality, lfPitchAndFamily;
	CHAR lfFaceName[LF_FACESIZE];
} LOGFONTA, LOGFONT, *PLOGFONT, *LPLOGFONT, *LPLOGFONTA;
typedef struct tagLOGFONTW {
	LONG lfHeight, lfWidth, lfEscapement, lfOrientation, lfWeight;
	BYTE lfItalic, lfUnderline, lfStrikeOut, lfCharSet, lfOutPrecision, lfClipPrecision, lfQuality, lfPitchAndFamily;
	WCHAR lfFaceName[LF_FACESIZE];
} LOGFONTW, *LPLOGFONTW;
typedef struct tagTEXTMETRICA {
	LONG tmHeight, tmAscent, tmDescent, tmInternalLeading, tmExternalLeading, tmAveCharWidth, tmMaxCharWidth,
		tmWeight, tmOverhang, tmDigitizedAspectX, tmDigitizedAspectY;
	BYTE tmFirstChar, tmLastChar, tmDefaultChar, tmBreakChar, tmItalic, tmUnderlined, tmStruckOut, tmPitchAndFamily, tmCharSet;
} TEXTMETRICA, TEXTMETRIC, *LPTEXTMETRICA, *LPTEXTMETRIC;
typedef struct tagTEXTMETRICW {
	LONG tmHeight, tmAscent, tmDescent, tmInternalLeading, tmExternalLeading, tmAveCharWidth, tmMaxCharWidth,
		tmWeight, tmOverhang, tmDigitizedAspectX, tmDigitizedAspectY;
	WCHAR tmFirstChar, tmLastChar, tmDefaultChar, tmBreakChar;
	BYTE tmItalic, tmUnderlined, tmStruckOut, tmPitchAndFamily, tmCharSet;
} TEXTMETRICW, *LPTEXTMETRICW;
typedef struct tagBITMAPINFOHEADER {
	DWORD biSize; LONG biWidth, biHeight; WORD biPlanes, biBitCount;
	DWORD biCompression, biSizeImage; LONG biXPelsPerMeter, biYPelsPerMeter; DWORD biClrUsed, biClrImportant;
} BITMAPINFOHEADER, *LPBITMAPINFOHEADER, *PBITMAPINFOHEADER;
typedef struct tagRGBQUAD { BYTE rgbBlue, rgbGreen, rgbRed, rgbReserved; } RGBQUAD;
typedef struct tagBITMAPINFO { BITMAPINFOHEADER bmiHeader; RGBQUAD bmiColors[1]; } BITMAPINFO, *LPBITMAPINFO;
#pragma pack(push, 2)
typedef struct tagBITMAPFILEHEADER { WORD bfType; DWORD bfSize; WORD bfReserved1, bfReserved2; DWORD bfOffBits; } BITMAPFILEHEADER;
#pragma pack(pop)
#define BI_RGB 0L
#define DIB_RGB_COLORS 0

// ---------------------------------------------------------------- COM
typedef struct _GUID { uint32_t Data1; uint16_t Data2; uint16_t Data3; uint8_t Data4[8]; } GUID;
typedef GUID IID, CLSID;
typedef GUID* LPGUID;
typedef const GUID* LPCGUID;
typedef IID* LPIID;
typedef CLSID* LPCLSID;
#ifdef __cplusplus
#define REFGUID const GUID&
#define REFIID const IID&
#define REFCLSID const IID&
inline bool operator==(REFGUID a, REFGUID b) { return memcmp(&a, &b, sizeof(GUID)) == 0; }
inline bool operator!=(REFGUID a, REFGUID b) { return !(a == b); }
#else
#define REFGUID const GUID*
#define REFIID const IID*
#define REFCLSID const IID*
#endif
#define DEFINE_GUID(name, l, w1, w2, b1, b2, b3, b4, b5, b6, b7, b8) \
	static const GUID name = { l, w1, w2, { b1, b2, b3, b4, b5, b6, b7, b8 } }
#define IsEqualGUID(a, b) (memcmp(&(a), &(b), sizeof(GUID)) == 0)
#define IsEqualIID IsEqualGUID

#define S_OK ((HRESULT)0)
#define S_FALSE ((HRESULT)1)
#define E_FAIL ((HRESULT)0x80004005L)
#define E_NOTIMPL ((HRESULT)0x80004001L)
#define E_NOINTERFACE ((HRESULT)0x80004002L)
#define E_POINTER ((HRESULT)0x80004003L)
#define E_OUTOFMEMORY ((HRESULT)0x8007000EL)
#define E_INVALIDARG ((HRESULT)0x80070057L)
#define E_UNEXPECTED ((HRESULT)0x8000FFFFL)
#define E_ABORT ((HRESULT)0x80004004L)
#define SUCCEEDED(hr) (((HRESULT)(hr)) >= 0)
#define FAILED(hr) (((HRESULT)(hr)) < 0)
#define MAKE_HRESULT(sev, fac, code) ((HRESULT)(((unsigned long)(sev) << 31) | ((unsigned long)(fac) << 16) | ((unsigned long)(code))))
#define HRESULT_FROM_WIN32(x) ((HRESULT)(x) <= 0 ? ((HRESULT)(x)) : ((HRESULT)(((x) & 0x0000FFFF) | (7 << 16) | 0x80000000)))
#define FACILITY_WIN32 7

#ifdef __cplusplus
#define interface struct
#define STDMETHODCALLTYPE
#define STDMETHODVCALLTYPE
#define STDAPICALLTYPE
#define STDMETHOD(method) virtual HRESULT STDMETHODCALLTYPE method
#define STDMETHOD_(type, method) virtual type STDMETHODCALLTYPE method
#define STDMETHODV(method) virtual HRESULT STDMETHODVCALLTYPE method
#define STDMETHODV_(type, method) virtual type STDMETHODVCALLTYPE method
#define STDMETHODIMP HRESULT STDMETHODCALLTYPE
#define STDMETHODIMP_(type) type STDMETHODCALLTYPE
#define STDAPI extern "C" HRESULT STDAPICALLTYPE
#define STDAPI_(type) extern "C" type STDAPICALLTYPE
#define PURE = 0
#define THIS_
#define THIS void
#define DECLARE_INTERFACE(iface) interface DECLSPEC_NOVTABLE iface
#define DECLARE_INTERFACE_(iface, baseiface) interface DECLSPEC_NOVTABLE iface : public baseiface
#define DECLARE_INTERFACE_IID_(iface, baseiface, iid) DECLARE_INTERFACE_(iface, baseiface)
#define MIDL_INTERFACE(x) struct DECLSPEC_NOVTABLE
#define BEGIN_INTERFACE
#define END_INTERFACE

struct IUnknown
{
	virtual HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) = 0;
	virtual ULONG STDMETHODCALLTYPE AddRef() = 0;
	virtual ULONG STDMETHODCALLTYPE Release() = 0;
	virtual ~IUnknown() = default;
};
typedef IUnknown* LPUNKNOWN;
struct IStream;
#endif
typedef struct _GLYPHMETRICSFLOAT* LPGLYPHMETRICSFLOAT;

// ---------------------------------------------------------------- MSVC CRT names
#define _stricmp strcasecmp
#define _strnicmp strncasecmp
#define stricmp strcasecmp
#define strnicmp strncasecmp
#define _strcmpi strcasecmp
#define strcmpi strcasecmp
#define _snprintf snprintf
#define _vsnprintf vsnprintf
#define _snwprintf swprintf
#define _strdup strdup
#define _access access
#define _unlink unlink
#define _getcwd getcwd
#define _chdir chdir
#define _rmdir rmdir
#define _fileno fileno
#define _isatty isatty
#define _atoi64 atoll
#define _strtoui64 strtoull
#define _strtoi64 strtoll
#define _wcsicmp wcscasecmp
#define _wcsnicmp wcsncasecmp
#define _finite isfinite
#define _isnan isnan
#define _alloca alloca
#define _hypot hypot
#define _copysign copysign
#define _fseeki64 fseeko
#define _ftelli64 ftello
#define _O_BINARY 0
#define O_BINARY 0
#define _S_IREAD S_IRUSR
#define _S_IWRITE S_IWUSR
#define ZeroMemory(p, n) memset((p), 0, (n))
#define FillMemory(p, n, v) memset((p), (v), (n))
#define CopyMemory(d, s, n) memcpy((d), (s), (n))
#define MoveMemory(d, s, n) memmove((d), (s), (n))
#define SecureZeroMemory ZeroMemory
#define _countof(a) (sizeof(a) / sizeof((a)[0]))
#define ARRAYSIZE(a) _countof(a)

#ifdef __cplusplus
inline int _mkdir(const char* path) { return mkdir(path, 0755); }
inline char* _strlwr(char* s) { for (char* p = s; *p; ++p) *p = (char)tolower((unsigned char)*p); return s; }
inline char* _strupr(char* s) { for (char* p = s; *p; ++p) *p = (char)toupper((unsigned char)*p); return s; }
#define strlwr _strlwr
#define strupr _strupr
inline char* _itoa(int v, char* buf, int radix)
{
	if (radix == 16) snprintf(buf, 33, "%x", (unsigned)v);
	else if (radix == 8) snprintf(buf, 33, "%o", (unsigned)v);
	else snprintf(buf, 33, "%d", v);
	return buf;
}
#define itoa _itoa
inline char* _ltoa(long v, char* buf, int radix) { return _itoa((int)v, buf, radix); }
inline char* _ultoa(unsigned long v, char* buf, int radix) { snprintf(buf, 33, radix == 16 ? "%lx" : "%lu", v); return buf; }
inline char* _i64toa(long long v, char* buf, int radix) { snprintf(buf, 65, radix == 16 ? "%llx" : "%lld", v); return buf; }
inline char* _ui64toa(unsigned long long v, char* buf, int radix) { snprintf(buf, 65, radix == 16 ? "%llx" : "%llu", v); return buf; }
#endif

// secure CRT (_s) functions: same result, truncating like the MSVC versions with _TRUNCATE
#ifdef __cplusplus
inline int strcpy_s(char* d, size_t n, const char* s) { if (!d || !n) return EINVAL; snprintf(d, n, "%s", s ? s : ""); return 0; }
template <size_t N> inline int strcpy_s(char (&d)[N], const char* s) { return strcpy_s(d, N, s); }
inline int strncpy_s(char* d, size_t n, const char* s, size_t c)
{
	if (!d || !n) return EINVAL;
	size_t l = s ? strnlen(s, c) : 0; if (l >= n) l = n - 1;
	if (l) memcpy(d, s, l); d[l] = 0; return 0;
}
template <size_t N> inline int strncpy_s(char (&d)[N], const char* s, size_t c) { return strncpy_s(d, N, s, c); }
inline int strcat_s(char* d, size_t n, const char* s) { size_t l = strnlen(d, n); if (l < n) snprintf(d + l, n - l, "%s", s ? s : ""); return 0; }
template <size_t N> inline int strcat_s(char (&d)[N], const char* s) { return strcat_s(d, N, s); }
inline int vsprintf_s(char* d, size_t n, const char* f, va_list a) { return vsnprintf(d, n, f, a); }
inline int sprintf_s(char* d, size_t n, const char* f, ...) { va_list a; va_start(a, f); int r = vsnprintf(d, n, f, a); va_end(a); return r; }
template <size_t N> inline int sprintf_s(char (&d)[N], const char* f, ...) { va_list a; va_start(a, f); int r = vsnprintf(d, N, f, a); va_end(a); return r; }
#define _TRUNCATE ((size_t)-1)
inline int _snprintf_s(char* d, size_t n, size_t c, const char* f, ...)
{
	va_list a; va_start(a, f);
	size_t m = (c == _TRUNCATE || c >= n) ? n : c + 1;
	int r = vsnprintf(d, m, f, a); va_end(a); return r;
}
template <size_t N> inline int _snprintf_s(char (&d)[N], size_t c, const char* f, ...)
{
	va_list a; va_start(a, f);
	size_t m = (c == _TRUNCATE || c >= N) ? N : c + 1;
	int r = vsnprintf(d, m, f, a); va_end(a); return r;
}
inline int _vsnprintf_s(char* d, size_t n, size_t c, const char* f, va_list a)
{
	size_t m = (c == _TRUNCATE || c >= n) ? n : c + 1;
	return vsnprintf(d, m, f, a);
}
inline int fopen_s(FILE** fp, const char* name, const char* mode) { *fp = fopen(name, mode); return *fp ? 0 : errno; }
inline int localtime_s(struct tm* out, const time_t* t) { return localtime_r(t, out) ? 0 : EINVAL; }
inline int gmtime_s(struct tm* out, const time_t* t) { return gmtime_r(t, out) ? 0 : EINVAL; }
#define sscanf_s sscanf
#define _strtok_s strtok_r
#define strtok_s strtok_r
#endif

// ---------------------------------------------------------------- simple API
#ifdef __cplusplus
// Engine time comes from Platform::Clock; these keep the old call sites compiling.
inline DWORD GetTickCount()
{
	timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
	return (DWORD)(ts.tv_sec * 1000ull + ts.tv_nsec / 1000000ull);
}
inline ULONGLONG GetTickCount64()
{
	timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
	return (ULONGLONG)(ts.tv_sec * 1000ull + ts.tv_nsec / 1000000ull);
}
inline DWORD timeGetTime() { return GetTickCount(); }
inline BOOL QueryPerformanceFrequency(LARGE_INTEGER* f) { f->QuadPart = 1000000000ll; return TRUE; }
inline BOOL QueryPerformanceCounter(LARGE_INTEGER* c)
{
	timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
	c->QuadPart = (LONGLONG)ts.tv_sec * 1000000000ll + ts.tv_nsec; return TRUE;
}
inline void Sleep(DWORD ms) { usleep((useconds_t)ms * 1000u); }
inline DWORD GetCurrentProcessId() { return (DWORD)getpid(); }
inline void OutputDebugStringA(LPCSTR s) { fputs(s, stderr); }
#define OutputDebugString OutputDebugStringA
inline DWORD GetLastError() { return (DWORD)errno; }
inline void SetLastError(DWORD e) { errno = (int)e; }

// Code page conversion: implemented in the platform layer (UTF-8 and the
// Windows code pages the locales use), declared here for the old call sites.
#define MB_PRECOMPOSED 0x1
#define WC_COMPOSITECHECK 0x200
int MultiByteToWideChar(UINT codePage, DWORD flags, LPCSTR src, int srcLen, LPWSTR dst, int dstLen);
int WideCharToMultiByte(UINT codePage, DWORD flags, LPCWSTR src, int srcLen, LPSTR dst, int dstLen, LPCSTR defChar, LPBOOL usedDefChar);
#endif

#include "WinCompatUser.h"	// window, message, GDI and registry names
#include "WinCompatFile.h"	// file API (POSIX backend in WinCompat.cpp)
