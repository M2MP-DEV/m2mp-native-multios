// SPDX-License-Identifier: MIT
#pragma once
// Part of WinCompat.h (non-Windows builds only): names from winuser.h,
// wingdi.h and winreg.h that the legacy code still spells out.
//
// Constants carry the Windows values. The functions fall into two groups:
// - real POSIX equivalents (GlobalAlloc, lstrlen, GetCurrentThreadId, ...)
// - "not on this system" stubs at the end: Win32 GDI, cursor, registry and
//   message box calls without a portable backend yet. They compile and report
//   failure; the features behind them move to Platform/ (window, cursor,
//   fonts, settings) and the RHI. docs/analysis/linux-client-blocker.md lists them.
#ifndef M2N_WINCOMPAT_H
#error "include WinCompat.h"
#endif

// ---------------------------------------------------------------- messages
#define WM_NULL 0x0000
#define WM_CREATE 0x0001
#define WM_DESTROY 0x0002
#define WM_MOVE 0x0003
#define WM_SIZE 0x0005
#define WM_ACTIVATE 0x0006
#define WM_SETFOCUS 0x0007
#define WM_KILLFOCUS 0x0008
#define WM_PAINT 0x000F
#define WM_CLOSE 0x0010
#define WM_QUIT 0x0012
#define WM_ACTIVATEAPP 0x001C
#define WM_SETCURSOR 0x0020
#define WM_INPUTLANGCHANGE 0x0051
#define WM_KEYDOWN 0x0100
#define WM_KEYUP 0x0101
#define WM_CHAR 0x0102
#define WM_SYSKEYDOWN 0x0104
#define WM_SYSKEYUP 0x0105
#define WM_SYSCHAR 0x0106
#define WM_IME_STARTCOMPOSITION 0x010D
#define WM_IME_ENDCOMPOSITION 0x010E
#define WM_IME_COMPOSITION 0x010F
#define WM_SYSCOMMAND 0x0112
#define WM_TIMER 0x0113
#define WM_MOUSEMOVE 0x0200
#define WM_LBUTTONDOWN 0x0201
#define WM_LBUTTONUP 0x0202
#define WM_LBUTTONDBLCLK 0x0203
#define WM_RBUTTONDOWN 0x0204
#define WM_RBUTTONUP 0x0205
#define WM_RBUTTONDBLCLK 0x0206
#define WM_MBUTTONDOWN 0x0207
#define WM_MBUTTONUP 0x0208
#define WM_MBUTTONDBLCLK 0x0209
#define WM_MOUSEWHEEL 0x020A
#define WM_IME_NOTIFY 0x0282
#define WM_USER 0x0400

// ---------------------------------------------------------------- window styles
#define WS_OVERLAPPED 0x00000000L
#define WS_POPUP 0x80000000L
#define WS_CHILD 0x40000000L
#define WS_MINIMIZE 0x20000000L
#define WS_VISIBLE 0x10000000L
#define WS_DISABLED 0x08000000L
#define WS_CLIPSIBLINGS 0x04000000L
#define WS_CLIPCHILDREN 0x02000000L
#define WS_MAXIMIZE 0x01000000L
#define WS_CAPTION 0x00C00000L
#define WS_BORDER 0x00800000L
#define WS_DLGFRAME 0x00400000L
#define WS_SYSMENU 0x00080000L
#define WS_THICKFRAME 0x00040000L
#define WS_MINIMIZEBOX 0x00020000L
#define WS_MAXIMIZEBOX 0x00010000L
#define WS_OVERLAPPEDWINDOW (WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX)
#define WS_POPUPWINDOW (WS_POPUP | WS_BORDER | WS_SYSMENU)
#define CS_VREDRAW 0x0001
#define CS_HREDRAW 0x0002
#define CS_DBLCLKS 0x0008
#define CS_OWNDC 0x0020
#define CS_CLASSDC 0x0040
#define SWP_NOSIZE 0x0001
#define SWP_NOMOVE 0x0002
#define SWP_NOZORDER 0x0004
#define SWP_SHOWWINDOW 0x0040
#define HWND_TOP ((HWND)0)
#define HWND_TOPMOST ((HWND)(LONG_PTR)-1)
#define HWND_NOTOPMOST ((HWND)(LONG_PTR)-2)
#define SW_HIDE 0
#define SW_SHOW 5
#define SW_MINIMIZE 6
#define SW_RESTORE 9
#define SM_CXSCREEN 0
#define SM_CYSCREEN 1
#define SM_CXFULLSCREEN 16
#define SM_CYFULLSCREEN 17

// ---------------------------------------------------------------- keys
#define VK_LBUTTON 0x01
#define VK_RBUTTON 0x02
#define VK_MBUTTON 0x04
#define VK_BACK 0x08
#define VK_TAB 0x09
#define VK_RETURN 0x0D
#define VK_SHIFT 0x10
#define VK_CONTROL 0x11
#define VK_MENU 0x12
#define VK_PAUSE 0x13
#define VK_CAPITAL 0x14
#define VK_ESCAPE 0x1B
#define VK_SPACE 0x20
#define VK_PRIOR 0x21
#define VK_NEXT 0x22
#define VK_END 0x23
#define VK_HOME 0x24
#define VK_LEFT 0x25
#define VK_UP 0x26
#define VK_RIGHT 0x27
#define VK_DOWN 0x28
#define VK_SNAPSHOT 0x2C
#define VK_INSERT 0x2D
#define VK_DELETE 0x2E
#define VK_LWIN 0x5B
#define VK_RWIN 0x5C
#define VK_NUMPAD0 0x60
#define VK_F1 0x70
#define VK_F2 0x71
#define VK_F3 0x72
#define VK_F4 0x73
#define VK_F5 0x74
#define VK_F6 0x75
#define VK_F7 0x76
#define VK_F8 0x77
#define VK_F9 0x78
#define VK_F10 0x79
#define VK_F11 0x7A
#define VK_F12 0x7B
#define VK_NUMLOCK 0x90
#define VK_SCROLL 0x91
#define VK_LSHIFT 0xA0
#define VK_RSHIFT 0xA1
#define VK_LCONTROL 0xA2
#define VK_RCONTROL 0xA3
#define VK_LMENU 0xA4
#define VK_RMENU 0xA5

// ---------------------------------------------------------------- message box
#define MB_OK 0x00000000L
#define MB_OKCANCEL 0x00000001L
#define MB_YESNO 0x00000004L
#define MB_ICONERROR 0x00000010L
#define MB_ICONSTOP MB_ICONERROR
#define MB_ICONHAND MB_ICONERROR
#define MB_ICONQUESTION 0x00000020L
#define MB_ICONWARNING 0x00000030L
#define MB_ICONEXCLAMATION MB_ICONWARNING
#define MB_ICONINFORMATION 0x00000040L
#define MB_TOPMOST 0x00040000L
#define IDOK 1
#define IDCANCEL 2
#define IDYES 6
#define IDNO 7

// ---------------------------------------------------------------- GDI
#define WHITE_BRUSH 0
#define BLACK_BRUSH 4
#define NULL_BRUSH 5
#define DEFAULT_GUI_FONT 17
#define TRANSPARENT 1
#define OPAQUE 2
#define ANSI_CHARSET 0
#define DEFAULT_CHARSET 1
#define SHIFTJIS_CHARSET 128
#define HANGUL_CHARSET 129
#define GB2312_CHARSET 134
#define CHINESEBIG5_CHARSET 136
#define GREEK_CHARSET 161
#define TURKISH_CHARSET 162
#define VIETNAMESE_CHARSET 163
#define HEBREW_CHARSET 177
#define ARABIC_CHARSET 178
#define BALTIC_CHARSET 186
#define RUSSIAN_CHARSET 204
#define THAI_CHARSET 222
#define EASTEUROPE_CHARSET 238
#define FW_NORMAL 400
#define FW_BOLD 700
#define OUT_DEFAULT_PRECIS 0
#define CLIP_DEFAULT_PRECIS 0
#define DEFAULT_QUALITY 0
#define ANTIALIASED_QUALITY 4
#define NONANTIALIASED_QUALITY 3
#define DEFAULT_PITCH 0
#define FF_DONTCARE 0
#define IMAGE_BITMAP 0
#define IMAGE_ICON 1
#define IMAGE_CURSOR 2
#define LR_DEFAULTCOLOR 0x0000
#define LR_LOADFROMFILE 0x0010
#define LR_VGACOLOR 0x0080
#define MAKEINTRESOURCEA(i) ((LPSTR)(ULONG_PTR)(WORD)(i))
#define MAKEINTRESOURCE MAKEINTRESOURCEA
#define IDC_ARROW MAKEINTRESOURCE(32512)
#ifndef MAKEFOURCC
#define MAKEFOURCC(c0, c1, c2, c3) ((DWORD)(BYTE)(c0) | ((DWORD)(BYTE)(c1) << 8) | ((DWORD)(BYTE)(c2) << 16) | ((DWORD)(BYTE)(c3) << 24))
#endif
typedef HICON HCURSOR;
typedef struct tagNEWTEXTMETRICEXA { TEXTMETRICA ntmTm; } NEWTEXTMETRICEXA;
typedef struct tagENUMLOGFONTEXA { LOGFONTA elfLogFont; BYTE elfFullName[64], elfStyle[32], elfScript[32]; } ENUMLOGFONTEXA;
typedef int (*FONTENUMPROCA)(const LOGFONTA*, const TEXTMETRICA*, DWORD, LPARAM);
#define FONTENUMPROC FONTENUMPROCA

// ---------------------------------------------------------------- registry
#define HKEY_CLASSES_ROOT ((HKEY)(ULONG_PTR)0x80000000)
#define HKEY_CURRENT_USER ((HKEY)(ULONG_PTR)0x80000001)
#define HKEY_LOCAL_MACHINE ((HKEY)(ULONG_PTR)0x80000002)
#define KEY_QUERY_VALUE 0x0001
#define KEY_SET_VALUE 0x0002
#define KEY_READ 0x20019
#define KEY_WRITE 0x20006
#define KEY_ALL_ACCESS 0xF003F
#define KEY_WOW64_64KEY 0x0100
#define REG_SZ 1
#define REG_BINARY 3
#define REG_DWORD 4
#define REG_OPTION_NON_VOLATILE 0
#define ERROR_SUCCESS 0L
#define ERROR_FILE_NOT_FOUND 2L
#define ERROR_PATH_NOT_FOUND 3L
#define ERROR_ACCESS_DENIED 5L
#define ERROR_INVALID_HANDLE 6L
#define ERROR_INSUFFICIENT_BUFFER 122L
#define ERROR_ALREADY_EXISTS 183L
#define ERROR_NO_MORE_ITEMS 259L
#define ERROR_CALL_NOT_IMPLEMENTED 120L
typedef LONG LSTATUS;
typedef DWORD REGSAM;

// ---------------------------------------------------------------- memory, threads, strings
#define GMEM_FIXED 0x0000
#define GMEM_MOVEABLE 0x0002
#define GMEM_ZEROINIT 0x0040
#define GHND (GMEM_MOVEABLE | GMEM_ZEROINIT)
#define GPTR (GMEM_FIXED | GMEM_ZEROINIT)
#define MAX_COMPUTERNAME_LENGTH 15
typedef HANDLE HGLOBAL;
typedef unsigned char UCHAR, *PUCHAR;
#define __min(a, b) (((a) < (b)) ? (a) : (b))
#define __max(a, b) (((a) > (b)) ? (a) : (b))
#define GetCurrentTime() GetTickCount()
#define _chmod chmod

#include <pthread.h>
#ifdef __cplusplus
inline HGLOBAL GlobalAlloc(UINT flags, SIZE_T n) { return (flags & GMEM_ZEROINIT) ? calloc(1, n ? n : 1) : malloc(n ? n : 1); }
inline LPVOID GlobalLock(HGLOBAL h) { return h; }
inline BOOL GlobalUnlock(HGLOBAL) { return TRUE; }
inline HGLOBAL GlobalFree(HGLOBAL h) { free(h); return nullptr; }
inline int lstrlenA(LPCSTR s) { return s ? (int)strlen(s) : 0; }
#define lstrlen lstrlenA
inline DWORD GetCurrentThreadId() { return (DWORD)(uintptr_t)pthread_self(); }
// DBCS-aware character steps (code pages 932/936/949/950 and UTF-8)
BOOL IsDBCSLeadByteEx(UINT codePage, BYTE c);
LPSTR CharNextExA(WORD codePage, LPCSTR p, DWORD flags);
LPSTR CharPrevExA(WORD codePage, LPCSTR start, LPCSTR p, DWORD flags);
// _ecvt: digits of v, decimal point position and sign (one buffer per thread)
char* _ecvt(double v, int digits, int* decpt, int* sign);

// ---------------------------------------------------------------- not on this system (stubs)
// Message box: printed to stderr until the platform layer shows one (SDL_ShowSimpleMessageBox).
int MessageBoxA(HWND, LPCSTR text, LPCSTR caption, UINT type);
#define MessageBox MessageBoxA
// backed by the platform layer (WinCompat.cpp)
void PostQuitMessage(int);		// Platform::RequestQuit()
int GetSystemMetrics(int index);	// SM_C?SCREEN, SM_C?FULLSCREEN: Platform::ScreenWidth/Height()
inline SHORT GetAsyncKeyState(int) { return 0; }	// keys come as Platform events
inline BOOL SetRect(LPRECT r, int l, int t, int rr, int b) { r->left = l; r->top = t; r->right = rr; r->bottom = b; return TRUE; }
inline BOOL SetWindowPos(HWND, HWND, int, int, int, int, UINT) { return FALSE; }
inline BOOL SetCursorPos(int, int) { return FALSE; }
inline int ShowCursor(BOOL show) { return show ? 0 : -1; }
inline HCURSOR SetCursor(HCURSOR) { return nullptr; }
inline BOOL DestroyCursor(HCURSOR) { return TRUE; }
inline HANDLE LoadImageA(HINSTANCE, LPCSTR, UINT, int, int, UINT) { return nullptr; }
#define LoadImage LoadImageA
inline HCURSOR LoadCursorA(HINSTANCE, LPCSTR) { return nullptr; }
#define LoadCursor LoadCursorA
inline int LoadStringA(HINSTANCE, UINT, LPSTR buf, int n) { if (buf && n) *buf = 0; return 0; }
#define LoadString LoadStringA
inline BOOL AllocConsole() { return FALSE; }
// COM: nothing to initialise
#define COINIT_APARTMENTTHREADED 0x2
#define COINIT_MULTITHREADED 0x0
inline HRESULT CoInitialize(LPVOID) { return S_FALSE; }
inline HRESULT CoInitializeEx(LPVOID, DWORD) { return S_FALSE; }
inline void CoUninitialize() {}
// GDI (text bar, DIB, font enumeration)
inline HDC GetDC(HWND) { return nullptr; }
inline int ReleaseDC(HWND, HDC) { return 0; }
inline HDC CreateCompatibleDC(HDC) { return nullptr; }
inline BOOL DeleteDC(HDC) { return TRUE; }
inline BOOL DeleteObject(HANDLE) { return TRUE; }
inline HANDLE SelectObject(HDC, HANDLE) { return nullptr; }
inline HANDLE GetStockObject(int) { return nullptr; }
inline HBITMAP CreateDIBSection(HDC, const BITMAPINFO*, UINT, void** bits, HANDLE, DWORD) { if (bits) *bits = nullptr; return nullptr; }
inline int SetDIBitsToDevice(HDC, int, int, DWORD, DWORD, int, int, UINT, UINT, const void*, const BITMAPINFO*, UINT) { return 0; }
inline COLORREF SetTextColor(HDC, COLORREF) { return 0; }
inline COLORREF SetBkColor(HDC, COLORREF) { return 0; }
inline int SetBkMode(HDC, int) { return 0; }
inline BOOL TextOutA(HDC, int, int, LPCSTR, int) { return FALSE; }
#define TextOut TextOutA
inline BOOL GetTextExtentPoint32A(HDC, LPCSTR, int, LPSIZE s) { if (s) s->cx = s->cy = 0; return FALSE; }
#define GetTextExtentPoint32 GetTextExtentPoint32A
inline HFONT CreateFontIndirectA(const LOGFONTA*) { return nullptr; }
#define CreateFontIndirect CreateFontIndirectA
inline int EnumFontFamiliesExA(HDC, LPLOGFONTA, FONTENUMPROCA, LPARAM, DWORD) { return 0; }
#define EnumFontFamiliesEx EnumFontFamiliesExA
// process, timer, module, monitor, mouse
#define CLSCTX_INPROC_SERVER 0x1
inline HRESULT CoCreateInstance(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID* out) { if (out) *out = nullptr; return E_NOTIMPL; }
inline HANDLE GetCurrentProcess() { return (HANDLE)(LONG_PTR)-1; }	// pseudo handle, as on Windows
typedef struct timecaps_tag { UINT wPeriodMin, wPeriodMax; } TIMECAPS, *LPTIMECAPS;
#define TIMERR_NOERROR 0
inline UINT timeGetDevCaps(LPTIMECAPS tc, UINT) { tc->wPeriodMin = 1; tc->wPeriodMax = 1000000; return TIMERR_NOERROR; }
inline UINT timeBeginPeriod(UINT) { return TIMERR_NOERROR; }
inline UINT timeEndPeriod(UINT) { return TIMERR_NOERROR; }
inline HANDLE CreateMutexA(LPSECURITY_ATTRIBUTES, BOOL, LPCSTR) { return nullptr; }
#define CreateMutex CreateMutexA
inline BOOL ReleaseMutex(HANDLE) { return TRUE; }
inline HMODULE GetModuleHandleA(LPCSTR) { return nullptr; }
#define GetModuleHandle GetModuleHandleA
inline FARPROC GetProcAddress(HMODULE, LPCSTR) { return nullptr; }
inline HMODULE LoadLibraryA(LPCSTR) { return nullptr; }
#define LoadLibrary LoadLibraryA
inline BOOL FreeLibrary(HMODULE) { return TRUE; }
inline BOOL SetProcessDPIAware() { return TRUE; }
inline BOOL GetComputerNameA(LPSTR buf, LPDWORD n)
{
	if (!buf || !n || gethostname(buf, *n) != 0) return FALSE;
	buf[*n - 1] = 0; *n = (DWORD)strlen(buf); return TRUE;
}
#define GetComputerName GetComputerNameA
inline BOOL SetFileAttributesA(LPCSTR, DWORD) { return TRUE; }
#define SetFileAttributes SetFileAttributesA
inline SHORT GetKeyState(int) { return 0; }
inline BOOL GetCursorPos(LPPOINT p) { if (p) p->x = p->y = 0; return FALSE; }
inline HWND FindWindowA(LPCSTR, LPCSTR) { return nullptr; }
#define FindWindow FindWindowA
#define MONITOR_DEFAULTTONULL 0
#define MONITOR_DEFAULTTOPRIMARY 1
#define MONITOR_DEFAULTTONEAREST 2
typedef struct tagMONITORINFO { DWORD cbSize; RECT rcMonitor, rcWork; DWORD dwFlags; } MONITORINFO, *LPMONITORINFO;
inline HMONITOR MonitorFromPoint(POINT, DWORD) { return nullptr; }
inline HMONITOR MonitorFromWindow(HWND, DWORD) { return nullptr; }
inline BOOL GetMonitorInfoA(HMONITOR, LPMONITORINFO) { return FALSE; }
#define GetMonitorInfo GetMonitorInfoA
typedef struct _SYSTEM_INFO {
	WORD wProcessorArchitecture, wReserved; DWORD dwPageSize; LPVOID lpMinimumApplicationAddress, lpMaximumApplicationAddress;
	DWORD_PTR dwActiveProcessorMask; DWORD dwNumberOfProcessors, dwProcessorType, dwAllocationGranularity; WORD wProcessorLevel, wProcessorRevision;
} SYSTEM_INFO, *LPSYSTEM_INFO;
inline void GetSystemInfo(LPSYSTEM_INFO si)
{
	memset(si, 0, sizeof(*si));
	si->dwPageSize = (DWORD)sysconf(_SC_PAGESIZE);
	si->dwAllocationGranularity = 65536;	// as on Windows; a multiple of every page size
	si->dwNumberOfProcessors = (DWORD)sysconf(_SC_NPROCESSORS_ONLN);
}
inline HICON LoadIconA(HINSTANCE, LPCSTR) { return nullptr; }
#define LoadIcon LoadIconA
inline BOOL ClientToScreen(HWND, LPPOINT) { return TRUE; }	// window origin unknown here: unchanged
typedef struct tagSTICKYKEYS { UINT cbSize; DWORD dwFlags; } STICKYKEYS, *LPSTICKYKEYS;
#define SPI_GETSTICKYKEYS 0x003A
#define SPI_SETSTICKYKEYS 0x003B
#define SKF_STICKYKEYSON 0x00000001
#define SKF_AVAILABLE 0x00000002
#define SKF_HOTKEYACTIVE 0x00000004
inline BOOL SystemParametersInfoA(UINT, UINT, PVOID, UINT) { return FALSE; }
#define SystemParametersInfo SystemParametersInfoA
// x87 precision control: SSE/NEON maths has none
#define _MCW_PC 0x00030000
#define _PC_24 0x00020000
#define _PC_53 0x00010000
#define _PC_64 0x00000000
inline unsigned int _controlfp(unsigned int, unsigned int) { return 0; }
// shell folders: CSIDL_PERSONAL is $HOME/Documents
#define CSIDL_PERSONAL 0x0005
#define CSIDL_APPDATA 0x001A
BOOL SHGetSpecialFolderPathA(HWND, LPSTR path, int csidl, BOOL create);
#define SHGetSpecialFolderPath SHGetSpecialFolderPathA
// Registry: settings live in Platform::Settings (key=value file) instead
inline LSTATUS RegOpenKeyExA(HKEY, LPCSTR, DWORD, REGSAM, HKEY* out) { if (out) *out = nullptr; return ERROR_FILE_NOT_FOUND; }
inline LSTATUS RegCreateKeyExA(HKEY, LPCSTR, DWORD, LPSTR, DWORD, REGSAM, void*, HKEY* out, LPDWORD) { if (out) *out = nullptr; return ERROR_CALL_NOT_IMPLEMENTED; }
inline LSTATUS RegQueryValueExA(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD) { return ERROR_FILE_NOT_FOUND; }
inline LSTATUS RegSetValueExA(HKEY, LPCSTR, DWORD, DWORD, const BYTE*, DWORD) { return ERROR_CALL_NOT_IMPLEMENTED; }
inline LSTATUS RegEnumValueA(HKEY, DWORD, LPSTR, LPDWORD, LPDWORD, LPDWORD, LPBYTE, LPDWORD) { return ERROR_NO_MORE_ITEMS; }
inline LSTATUS RegCloseKey(HKEY) { return ERROR_SUCCESS; }
#define RegOpenKeyEx RegOpenKeyExA
#define RegCreateKeyEx RegCreateKeyExA
#define RegQueryValueEx RegQueryValueExA
#define RegSetValueEx RegSetValueExA
#define RegEnumValue RegEnumValueA
#endif
