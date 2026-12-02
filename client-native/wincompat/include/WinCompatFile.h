// SPDX-License-Identifier: MIT
#pragma once
// Part of WinCompat.h (non-Windows builds only): the Win32 file API subset
// the application uses (file classes, packs, property files, screenshots).
// POSIX backend in WinCompat.cpp. Paths may use '\' and any letter case, as
// on Windows: M2CompatPath() turns them into an existing POSIX path.
#ifndef M2N_WINCOMPAT_H
#error "include WinCompat.h"
#endif

#define GENERIC_READ 0x80000000u
#define GENERIC_WRITE 0x40000000u
#define FILE_SHARE_READ 0x00000001
#define FILE_SHARE_WRITE 0x00000002
#define FILE_SHARE_DELETE 0x00000004
#define CREATE_NEW 1
#define CREATE_ALWAYS 2
#define OPEN_EXISTING 3
#define OPEN_ALWAYS 4
#define TRUNCATE_EXISTING 5
#define FILE_ATTRIBUTE_READONLY 0x00000001
#define FILE_ATTRIBUTE_HIDDEN 0x00000002
#define FILE_ATTRIBUTE_DIRECTORY 0x00000010
#define FILE_ATTRIBUTE_ARCHIVE 0x00000020
#define FILE_ATTRIBUTE_NORMAL 0x00000080
#define FILE_FLAG_SEQUENTIAL_SCAN 0x08000000
#define FILE_FLAG_RANDOM_ACCESS 0x10000000
#define INVALID_FILE_ATTRIBUTES ((DWORD)-1)
#define INVALID_FILE_SIZE ((DWORD)0xFFFFFFFF)
#define INVALID_SET_FILE_POINTER ((DWORD)-1)
#define FILE_BEGIN 0
#define FILE_CURRENT 1
#define FILE_END 2
#define PAGE_READONLY 0x02
#define PAGE_READWRITE 0x04
#define FILE_MAP_WRITE 0x0002
#define FILE_MAP_READ 0x0004
#define FILE_MAP_ALL_ACCESS 0x000F001F

typedef struct _WIN32_FIND_DATAA {
	DWORD dwFileAttributes;
	FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
	DWORD nFileSizeHigh, nFileSizeLow;
	DWORD dwReserved0, dwReserved1;
	CHAR cFileName[MAX_PATH];
	CHAR cAlternateFileName[14];
} WIN32_FIND_DATAA, WIN32_FIND_DATA, *PWIN32_FIND_DATAA, *LPWIN32_FIND_DATAA, *LPWIN32_FIND_DATA;

#ifdef __cplusplus
#include <string>

// '\' -> '/', and each path part matched without regard to case when the
// exact spelling does not exist (data files and scripts spell names freely)
std::string M2CompatPath(const char* path);

HANDLE CreateFileA(LPCSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES, DWORD disposition, DWORD flags, HANDLE);
BOOL ReadFile(HANDLE, LPVOID buf, DWORD n, LPDWORD read, LPOVERLAPPED);
BOOL WriteFile(HANDLE, LPCVOID buf, DWORD n, LPDWORD written, LPOVERLAPPED);
DWORD SetFilePointer(HANDLE, LONG distance, PLONG distanceHigh, DWORD method);
DWORD GetFileSize(HANDLE, LPDWORD high);
BOOL FlushFileBuffers(HANDLE);
BOOL CloseHandle(HANDLE);

HANDLE CreateFileMappingA(HANDLE file, LPSECURITY_ATTRIBUTES, DWORD protect, DWORD sizeHigh, DWORD sizeLow, LPCSTR name);
LPVOID MapViewOfFile(HANDLE mapping, DWORD access, DWORD offsetHigh, DWORD offsetLow, SIZE_T bytes);
BOOL UnmapViewOfFile(LPCVOID view);

HANDLE FindFirstFileA(LPCSTR pattern, LPWIN32_FIND_DATAA data);
BOOL FindNextFileA(HANDLE, LPWIN32_FIND_DATAA data);
BOOL FindClose(HANDLE);

BOOL CreateDirectoryA(LPCSTR path, LPSECURITY_ATTRIBUTES);
BOOL RemoveDirectoryA(LPCSTR path);
BOOL DeleteFileA(LPCSTR path);
BOOL MoveFileA(LPCSTR from, LPCSTR to);
BOOL CopyFileA(LPCSTR from, LPCSTR to, BOOL failIfExists);
DWORD GetFileAttributesA(LPCSTR path);
DWORD GetTempPathA(DWORD n, LPSTR buf);
UINT GetTempFileNameA(LPCSTR dir, LPCSTR prefix, UINT unique, LPSTR out);
DWORD GetCurrentDirectoryA(DWORD n, LPSTR buf);
BOOL SetCurrentDirectoryA(LPCSTR path);
DWORD GetModuleFileNameA(HINSTANCE, LPSTR buf, DWORD n);	// the executable
UINT GetWindowsDirectoryA(LPSTR buf, UINT n);			// empty: there is none
DWORD GetPrivateProfileStringA(LPCSTR section, LPCSTR key, LPCSTR def, LPSTR out, DWORD n, LPCSTR file);

#define CreateFile CreateFileA
#define CreateFileMapping CreateFileMappingA
#define FindFirstFile FindFirstFileA
#define FindNextFile FindNextFileA
#define CreateDirectory CreateDirectoryA
#define RemoveDirectory RemoveDirectoryA
#define DeleteFile DeleteFileA
#define MoveFile MoveFileA
#define CopyFile CopyFileA
#define GetFileAttributes GetFileAttributesA
#define GetTempPath GetTempPathA
#define GetTempFileName GetTempFileNameA
#define GetCurrentDirectory GetCurrentDirectoryA
#define SetCurrentDirectory SetCurrentDirectoryA
#define GetModuleFileName GetModuleFileNameA
#define GetPrivateProfileString GetPrivateProfileStringA
#endif
