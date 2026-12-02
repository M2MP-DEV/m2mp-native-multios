// SPDX-License-Identifier: MIT
// Win32 backend of the platform layer: the only window procedure of the client.
// It turns window messages into Platform::Event and keeps the return values the
// client had before (CMSWindow/CMSApplication/CPythonApplication::WindowProcedure).
#include "../../include/Platform.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <windowsx.h>
#include <imm.h>
#include <shlobj.h>
#include <shellapi.h>
#include <cstdio>
#include <cstdlib>
#include <set>

#pragma comment(lib, "imm32.lib")
#pragma comment(lib, "shell32.lib")

namespace Platform
{
	namespace
	{
		HINSTANCE g_instance = nullptr;
		bool g_quit = false;

		void Send(Window* w, Event& e)
		{
			if (w->m_sink)
				w->m_sink->OnPlatformEvent(e);
		}

		// DirectInput-compatible key code (DIK_*) from a key message: the scan
		// code, +0x80 for extended keys; Pause and NumLock share 0x45 and are
		// told apart by the extended bit the other way round
		int KeyCode(WPARAM vk, LPARAM lParam)
		{
			int sc = (lParam >> 16) & 0xFF;
			bool ext = ((lParam >> 24) & 1) != 0;
			if (sc == 0) // synthetic message without scan code
			{
				const UINT v = MapVirtualKeyA(static_cast<UINT>(vk), MAPVK_VK_TO_VSC_EX);
				sc = v & 0xFF;
				ext = (v & 0xFF00) == 0xE000;
			}
			if (sc == 0x45)
				return ext ? 0x45 : 0xC5;	// DIK_NUMLOCK : DIK_PAUSE
			return sc | (ext ? 0x80 : 0);
		}

		Event Key(EventType t, WPARAM wParam, LPARAM lParam, bool system)
		{
			Event e{ t };
			e.key = LOWORD(wParam);
			e.scancode = KeyCode(wParam, lParam);
			e.repeat = t == EventType::KeyDown && ((lParam >> 30) & 1) != 0;
			e.system = system;
			return e;
		}

		// TextInput from WM_CHAR. The window is an ANSI window, so wParam is one
		// byte in the code page of the active keyboard layout; codeUnit keeps it
		// unchanged for the IME, text is the same character as UTF-8 (empty for
		// a lone DBCS lead byte)
		Event Text(WPARAM wParam, LPARAM lParam)
		{
			Event e{ EventType::TextInput };
			e.codeUnit = static_cast<std::uint32_t>(wParam);
			e.lparam = lParam;

			char cpName[8] = {};
			UINT cp = CP_ACP;
			const LANGID lang = LOWORD(reinterpret_cast<std::uintptr_t>(GetKeyboardLayout(0)));
			if (GetLocaleInfoA(MAKELCID(lang, SORT_DEFAULT), LOCALE_IDEFAULTANSICODEPAGE, cpName, sizeof(cpName)))
				cp = static_cast<UINT>(atoi(cpName));

			const char c = static_cast<char>(wParam & 0xFF);
			wchar_t wc = 0;
			if (!IsDBCSLeadByteEx(cp, static_cast<BYTE>(c)) && MultiByteToWideChar(cp, 0, &c, 1, &wc, 1) == 1)
			{
				char utf8[4];
				const int n = WideCharToMultiByte(CP_UTF8, 0, &wc, 1, utf8, sizeof(utf8), nullptr, nullptr);
				e.text.assign(utf8, n > 0 ? n : 0);
			}
			return e;
		}

		Event Mouse(EventType t, MouseButton b, LPARAM lParam)
		{
			Event e{ t };
			e.button = b;
			e.x = short(LOWORD(lParam));
			e.y = short(HIWORD(lParam));
			return e;
		}

		LRESULT CALLBACK WindowProcedure(HWND hWnd, UINT uiMsg, WPARAM wParam, LPARAM lParam)
		{
			auto* w = reinterpret_cast<Window*>(GetWindowLongPtr(hWnd, GWLP_USERDATA));
			if (!w)
				return DefWindowProc(hWnd, uiMsg, wParam, lParam);

			switch (uiMsg)
			{
				case WM_SYSCOMMAND:
					if (wParam == SC_KEYMENU) // @fixme032: Alt alone must not open the system menu
						return 0;
					break;

				case WM_ACTIVATEAPP:
				{
					w->m_active = (wParam == WA_ACTIVE) || (wParam == WA_CLICKACTIVE);
					Event e{ w->m_active ? EventType::Activated : EventType::Deactivated };
					Send(w, e);
					break;
				}

				// a typed character (the IME's composition results never come as
				// WM_CHAR: the game reads them from WM_IME_COMPOSITION itself)
				case WM_CHAR:
				{
					Event e = Text(wParam, lParam);
					Send(w, e);
					if (e.handled)
						return e.result;
					break;
				}

				// Windows IME: the game's IME (EterLib/IME.cpp) answers these
				// itself and the default procedure never sees them
				case WM_INPUTLANGCHANGE:
				case WM_IME_STARTCOMPOSITION:
				case WM_IME_COMPOSITION:
				case WM_IME_ENDCOMPOSITION:
				case WM_IME_NOTIFY:
				{
					Event e{ EventType::Native };
					e.msg = uiMsg;
					e.wparam = wParam;
					e.lparam = lParam;
					Send(w, e);
					if (e.handled)
						return e.result;
					break;
				}

				case WM_IME_SETCONTEXT:
					// the game draws composition and candidates itself
					lParam &= ~(ISC_SHOWUICOMPOSITIONWINDOW | ISC_SHOWUIALLCANDIDATEWINDOW);
					break;

				case WM_KEYDOWN:
				case WM_SYSKEYDOWN:
				{
					Event e = Key(EventType::KeyDown, wParam, lParam, uiMsg == WM_SYSKEYDOWN);
					Send(w, e);
					break;
				}

				case WM_KEYUP:
				{
					Event e = Key(EventType::KeyUp, wParam, lParam, false);
					Send(w, e);
					break;
				}

				case WM_LBUTTONDOWN:
				{
					Event e = Mouse(EventType::MouseButtonDown, MouseButton::Left, lParam);
					Send(w, e);
					return 0;
				}
				case WM_LBUTTONUP:
				{
					Event e = Mouse(EventType::MouseButtonUp, MouseButton::Left, lParam);
					Send(w, e);
					return 0;
				}
				case WM_MBUTTONDOWN:
				{
					Event e = Mouse(EventType::MouseButtonDown, MouseButton::Middle, lParam);
					Send(w, e);
					break;
				}
				case WM_MBUTTONUP:
				{
					Event e = Mouse(EventType::MouseButtonUp, MouseButton::Middle, lParam);
					Send(w, e);
					break;
				}
				case WM_RBUTTONDOWN:
				{
					Event e = Mouse(EventType::MouseButtonDown, MouseButton::Right, lParam);
					Send(w, e);
					return 0;
				}
				case WM_RBUTTONUP:
				{
					Event e = Mouse(EventType::MouseButtonUp, MouseButton::Right, lParam);
					Send(w, e);
					return 0;
				}

				case WM_MOUSEWHEEL:
				{
					Event e{ EventType::MouseWheel };
					e.wheel = GET_WHEEL_DELTA_WPARAM(wParam);
					Send(w, e);
					break;
				}

				case WM_SIZE:
				{
					Event e{ EventType::Resized };
					e.w = short(LOWORD(lParam));
					e.h = short(HIWORD(lParam));
					e.sizeState = wParam == SIZE_RESTORED ? SizeState::Restored
								: wParam == SIZE_MINIMIZED ? SizeState::Minimized
								: wParam == SIZE_MAXIMIZED ? SizeState::Maximized : SizeState::Other;
					Send(w, e);
					if (wParam == SIZE_MINIMIZED)
					{
						InvalidateRect(hWnd, nullptr, true);
						w->m_active = false;
						w->m_visible = false;
					}
					else
					{
						w->m_active = true;
						w->m_visible = true;
					}
					break;
				}

				case WM_EXITSIZEMOVE:
				{
					Event e{ EventType::MoveSizeEnd };
					Send(w, e);
					break;
				}

				case WM_SYSKEYUP:
				{
					Event e = Key(EventType::KeyUp, wParam, lParam, true);
					Send(w, e);
					if (LOWORD(wParam) == VK_MENU) // Alt released: no menu activation
						return FALSE;
					break;
				}

				case WM_SETCURSOR:
				{
					Event e{ EventType::SetCursor };
					Send(w, e);
					if (e.handled)
						return 0;
					break;
				}

				case WM_CLOSE:
				{
					Event e{ EventType::CloseRequested };
					Send(w, e);
					if (!e.handled)
						PostQuitMessage(0);
					return 0;
				}

				case WM_DESTROY:
					return 0;
			}

			return DefWindowProc(hWnd, uiMsg, wParam, lParam);
		}

		const char* RegisterClassFor(const WindowDesc& d)
		{
			static std::set<std::string> s_classes;
			char name[128];
			std::snprintf(name, sizeof(name), "eter - s%lx:b%x:c%d", d.nativeClassStyle, d.brush, d.cursorResource);
			auto it = s_classes.find(name);
			if (it != s_classes.end())
				return it->c_str();

			WNDCLASSA wc{};
			wc.style = d.nativeClassStyle;
			wc.lpfnWndProc = WindowProcedure;
			wc.hInstance = g_instance;
			wc.hCursor = LoadCursorA(g_instance, MAKEINTRESOURCEA(d.cursorResource));
			wc.hIcon = d.nativeIcon ? static_cast<HICON>(d.nativeIcon) : LoadIconA(g_instance, IDI_APPLICATION);
			wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(d.brush));
			auto& stored = *s_classes.insert(name).first;
			wc.lpszClassName = stored.c_str();
			wc.lpszMenuName = "";
			if (!RegisterClassA(&wc))
				return "";
			return stored.c_str();
		}
	}

	Window::~Window()
	{
		Destroy();
	}

	bool Window::Create(const WindowDesc& d, EventSink* sink)
	{
		Destroy();
		m_sink = sink;
		HWND h = CreateWindowA(RegisterClassFor(d), d.title, d.nativeStyle, 0, 0, 0, 0, nullptr, nullptr, g_instance, nullptr);
		if (!h)
			return false;
		m_native = h;
		SetWindowLongPtr(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
		return true;
	}

	void Window::Destroy()
	{
		HWND h = static_cast<HWND>(m_native);
		if (!h)
			return;
		SetWindowLongPtr(h, GWLP_USERDATA, 0);
		if (IsWindow(h))
			DestroyWindow(h);
		m_native = nullptr;
		m_visible = false;
	}

	void Window::Show(bool visible)
	{
		m_visible = visible;
		ShowWindow(static_cast<HWND>(m_native), visible ? SW_SHOW : SW_HIDE);
	}

	void Window::SetTitle(const char* title) { SetWindowTextA(static_cast<HWND>(m_native), title); }

	void Window::SetPosition(int x, int y)
	{
		SetWindowPos(static_cast<HWND>(m_native), nullptr, x, y, 0, 0, SWP_NOZORDER | SWP_NOSIZE);
	}

	void Window::SetSize(int w, int h)
	{
		SetWindowPos(static_cast<HWND>(m_native), nullptr, 0, 0, w, h, SWP_NOZORDER | SWP_NOMOVE);
	}

	void Window::SetClientSize(int w, int h)
	{
		HWND hw = static_cast<HWND>(m_native);
		RECT rc;
		SetRect(&rc, 0, 0, w, h);
		AdjustWindowRectEx(&rc, GetWindowStyle(hw), GetMenu(hw) != nullptr, GetWindowExStyle(hw));
		MoveWindow(hw, 0, 0, rc.right - rc.left, rc.bottom - rc.top, FALSE);
	}

	void Window::SetBounds(int x, int y, int w, int h, bool topmost, bool show)
	{
		SetWindowPos(static_cast<HWND>(m_native), topmost ? HWND_TOP : nullptr, x, y, w, h, show ? SWP_SHOWWINDOW : 0);
	}

	void Window::Minimize() { ShowWindow(static_cast<HWND>(m_native), SW_MINIMIZE); }

	Rect Window::ClientRect() const
	{
		RECT rc{};
		::GetClientRect(static_cast<HWND>(m_native), &rc);
		return { rc.left, rc.top, rc.right, rc.bottom };
	}

	Rect Window::WindowRect() const
	{
		RECT rc{};
		::GetWindowRect(static_cast<HWND>(m_native), &rc);
		return { rc.left, rc.top, rc.right, rc.bottom };
	}

	void Window::MousePosition(int& x, int& y) const
	{
		POINT pt{};
		GetCursorPos(&pt);
		ScreenToClient(static_cast<HWND>(m_native), &pt);
		x = pt.x;
		y = pt.y;
	}

	void Window::WarpMouse(int x, int y)
	{
		POINT pt{ x, y };
		ClientToScreen(static_cast<HWND>(m_native), &pt);
		SetCursorPos(pt.x, pt.y);
	}

	void Window::CaptureMouse()
	{
		SetCapture(static_cast<HWND>(m_native));
		++m_captureCount;
	}

	void Window::ReleaseMouse()
	{
		if (--m_captureCount == 0)
			ReleaseCapture();
	}

	bool Window::HasMouseCapture() const { return GetCapture() == static_cast<HWND>(m_native); }

	void Window::SetNativeCursor(void* cursor) { ::SetCursor(static_cast<HCURSOR>(cursor)); }

	// Win32: EterLib/IME.cpp associates and detaches the input context
	// (CIME::EnableIME/DisableIME) and draws composition and candidates itself,
	// so the window only keeps the state here
	void Window::StartTextInput() { m_textInput = true; }
	void Window::StopTextInput() { m_textInput = false; }

	void Window::SetTextInputRect(const Rect& area, int cursor)
	{
		m_textInputArea = area;
		m_textInputCursor = cursor;
	}

	bool HasPendingEvents()
	{
		MSG msg;
		return PeekMessage(&msg, nullptr, 0, 0, PM_NOREMOVE) != FALSE;
	}

	bool PumpEvent()
	{
		if (g_quit)
			return false;
		MSG msg;
		if (!GetMessage(&msg, nullptr, 0, 0))
			return false;
		TranslateMessage(&msg);
		DispatchMessage(&msg);
		return true;
	}

	void RequestQuit()
	{
		PostQuitMessage(0);
	}

	void SetNativeInstance(void* instance) { g_instance = static_cast<HINSTANCE>(instance); }
	void* NativeInstance() { return g_instance; }

	int ScreenWidth() { return GetSystemMetrics(SM_CXSCREEN); }
	int ScreenHeight() { return GetSystemMetrics(SM_CYSCREEN); }

	void SetDisplayMode(int w, int h, int bpp)
	{
		DEVMODE dm{};
		dm.dmSize = sizeof(dm);
		dm.dmBitsPerPel = bpp;
		dm.dmPelsWidth = w;
		dm.dmPelsHeight = h;
		dm.dmFields = DM_BITSPERPEL | DM_PELSWIDTH | DM_PELSHEIGHT;
		if (ChangeDisplaySettings(&dm, CDS_FULLSCREEN) == DISP_CHANGE_RESTART)
			ChangeDisplaySettings(nullptr, 0);
	}

	void RestoreDisplayMode() { ChangeDisplaySettings(nullptr, 0); }

	namespace Clock
	{
		std::uint64_t Nanoseconds()
		{
			static const LONGLONG freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f.QuadPart; }();
			LARGE_INTEGER c;
			QueryPerformanceCounter(&c);
			return static_cast<std::uint64_t>(c.QuadPart / freq) * 1000000000ull
				 + static_cast<std::uint64_t>(c.QuadPart % freq) * 1000000000ull / freq;
		}

		std::uint32_t Milliseconds() { return static_cast<std::uint32_t>(Nanoseconds() / 1000000ull); }
	}

	namespace Paths
	{
		std::string BasePath()
		{
			char buf[MAX_PATH * 2] = {};
			DWORD n = GetModuleFileNameA(nullptr, buf, sizeof(buf));
			std::string p(buf, n);
			for (auto& c : p)
				if (c == '\\')
					c = '/';
			auto slash = p.find_last_of('/');
			return slash == std::string::npos ? std::string("./") : p.substr(0, slash + 1);
		}

		std::string PrefPath()
		{
			PWSTR wide = nullptr;
			std::string out;
			if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &wide)))
			{
				char buf[MAX_PATH * 3] = {};
				WideCharToMultiByte(CP_UTF8, 0, wide, -1, buf, sizeof(buf), nullptr, nullptr);
				out = buf;
				CoTaskMemFree(wide);
			}
			if (out.empty())
				return BasePath();
			for (auto& c : out)
				if (c == '\\')
					c = '/';
			out += "/" + AppName() + "/";
			static bool s_bMigrated = false;
			if (!s_bMigrated)
			{
				s_bMigrated = true;
				if (Detail::App().onUserFolder)
					Detail::App().onUserFolder(out);
			}
			CreateDirectoryA(out.c_str(), nullptr);
			return out;
		}
	}

	std::string MachineId()
	{
		char value[128] = {};
		DWORD size = sizeof(value) - 1;
		HKEY key;
		if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Cryptography", 0, KEY_READ | KEY_WOW64_64KEY, &key) == ERROR_SUCCESS)
		{
			RegQueryValueExA(key, "MachineGuid", nullptr, nullptr, reinterpret_cast<LPBYTE>(value), &size);
			RegCloseKey(key);
		}
		return value;
	}

	std::string ClipboardText()
	{
		std::string out;
		if (!OpenClipboard(nullptr))
			return out;
		if (const HANDLE handle = GetClipboardData(CF_UNICODETEXT))
		{
			if (const auto wide = static_cast<const wchar_t*>(GlobalLock(handle)))
			{
				const int n = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
				if (n > 1)
				{
					out.resize(n);
					WideCharToMultiByte(CP_UTF8, 0, wide, -1, &out[0], n, nullptr, nullptr);
					out.resize(n - 1);
				}
				GlobalUnlock(handle);
			}
		}
		CloseClipboard();
		return out;
	}

	bool SetClipboardText(const std::string& utf8)
	{
		const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
		if (n <= 0 || !OpenClipboard(nullptr))
			return false;
		EmptyClipboard();
		bool ok = false;
		if (const HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, n * sizeof(wchar_t)))
		{
			if (const auto wide = static_cast<wchar_t*>(GlobalLock(mem)))
			{
				MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, wide, n);
				GlobalUnlock(mem);
				ok = SetClipboardData(CF_UNICODETEXT, mem) != nullptr;
			}
			if (!ok)
				GlobalFree(mem);
		}
		CloseClipboard();
		return ok;
	}

	bool OpenURL(const std::string& url)
	{
		if (url.compare(0, 7, "http://") != 0 && url.compare(0, 8, "https://") != 0)
			return false;
		const int n = MultiByteToWideChar(CP_UTF8, 0, url.c_str(), -1, nullptr, 0);
		if (n <= 0)
			return false;
		std::wstring wide(n, L'\0');
		MultiByteToWideChar(CP_UTF8, 0, url.c_str(), -1, &wide[0], n);
		return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
	}
}
#endif
