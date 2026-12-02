// SPDX-License-Identifier: MIT
// Parts of the Windows compatibility layer that the platform layer backs
// (quit, screen size, per-user folder). Linux, macOS only; see WinCompat.h.
#include "WinCompat.h"
#include "Platform.h"

void PostQuitMessage(int)
{
	Platform::RequestQuit();
}

int GetSystemMetrics(int index)
{
	switch (index)
	{
		case SM_CXSCREEN: case SM_CXFULLSCREEN: return Platform::ScreenWidth();
		case SM_CYSCREEN: case SM_CYFULLSCREEN: return Platform::ScreenHeight();
		default: return 0;
	}
}

BOOL SHGetSpecialFolderPathA(HWND, LPSTR path, int csidl, BOOL create)
{
	const char* home = getenv("HOME");
	std::string dir = home && *home ? home : ".";
	if (csidl == CSIDL_PERSONAL)
		dir += "/Documents";
	else if (csidl == CSIDL_APPDATA)
		dir = Platform::Paths::PrefPath();
	if (create)
		mkdir(dir.c_str(), 0755);
	snprintf(path, MAX_PATH, "%s", dir.c_str());
	return TRUE;
}
