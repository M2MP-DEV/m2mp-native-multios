// SPDX-License-Identifier: MIT
// SDL3 backend of the platform layer (M2, CMake option M2_PLATFORM_SDL3).
// Same interface as PlatformWin32.cpp: window, events, clock, paths. Window,
// keys, mouse, focus, size and close come from SDL events. On Windows, a thin
// pre-procedure in front of SDL's window procedure hands the messages SDL3 does
// not offer in the form the game's IME needs (IMM32 composition, WM_CHAR,
// WM_SETCURSOR) to the game as Native events, until text input moves to
// SDL_EVENT_TEXT_* (then this part goes away).
#include "Platform.h"
#ifndef _WIN32
#include "FullscreenLayout.h"
#endif

#include <SDL3/SDL.h>

#include <map>
#ifndef _WIN32
#include <cmath>
#include <cstring>
#include <vector>
#endif
#include <string>

#ifndef _WIN32
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "stb_image.h"	// include path from CMake (third_party/stb)

// Icon and cursor images come from the application (SetAppIcon,
// SetCursorResources), not from files of this layer.
static const unsigned char* g_iconPng = nullptr;
static std::size_t g_iconPngSize = 0;
static const Platform::CursorResource* g_cursorResources = nullptr;
static std::size_t g_cursorResourceCount = 0;
#endif

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <windowsx.h>
#include <imm.h>
#pragma comment(lib, "imm32.lib")
#endif

#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>	// MachineId (IOPlatformUUID)
#include <IOKit/IOKitLib.h>
#endif

namespace Platform
{
	namespace
	{
		void* g_instance = nullptr;
		bool g_quit = false;
		bool g_sdlReady = false;
		std::map<SDL_WindowID, Window*> g_windows;
		std::map<const Window*, SDL_Window*> g_sdlWindows;
#ifndef _WIN32
		int g_gameWidth = 0, g_gameHeight = 0;
		bool g_desktopFullscreen = false;
		// The client size the game asked for (its back buffer). The
		// picture is stretched over the window, which the system may make
		// smaller (macOS keeps a window inside the screen); the game's
		// coordinates stay the asked size, the cursor is mapped to them.
		std::map<const SDL_Window*, std::pair<int, int> > g_clientSize;
		void ClearRelativeDrag(const Window* window, SDL_Window* sw);

		bool ClientSize(SDL_Window* sw, int& w, int& h)
		{
			const auto it = g_clientSize.find(sw);
			if (it == g_clientSize.end() || it->second.first <= 0 || it->second.second <= 0)
				return false;
			w = it->second.first;
			h = it->second.second;
			return true;
		}

		std::uint16_t CursorU16(const unsigned char* p)
		{
			return std::uint16_t(p[0]) | (std::uint16_t(p[1]) << 8);
		}

		std::uint32_t CursorU32(const unsigned char* p)
		{
			return std::uint32_t(CursorU16(p)) | (std::uint32_t(CursorU16(p + 2)) << 16);
		}

		bool DecodeCursorDib(const unsigned char* data, size_t size, int width, int height,
			std::vector<unsigned char>& rgba)
		{
			if (size < 40 || CursorU32(data) < 40 || CursorU32(data) > size ||
				CursorU32(data + 4) != unsigned(width) || CursorU32(data + 8) != unsigned(height * 2) ||
				CursorU16(data + 12) != 1 || CursorU32(data + 16) != 0)
				return false;

			const int bits = CursorU16(data + 14);
			if (bits != 1 && bits != 4 && bits != 8 && bits != 24 && bits != 32)
				return false;
			const size_t colors = bits <= 8 ? (CursorU32(data + 32) ? CursorU32(data + 32) : (1u << bits)) : 0;
			if (bits <= 8 && colors > (1u << bits))
				return false;
			const size_t palette = CursorU32(data);
			const size_t colorOffset = palette + colors * 4;
			const size_t colorStride = ((size_t(width) * bits + 31) / 32) * 4;
			const size_t maskStride = ((size_t(width) + 31) / 32) * 4;
			const size_t maskOffset = colorOffset + colorStride * height;
			if (colorOffset > size || maskOffset > size || maskStride * height > size - maskOffset)
				return false;

			bool hasAlpha = false;
			for (int y = 0; y < height; ++y)
			{
				const unsigned char* row = data + colorOffset + colorStride * (height - 1 - y);
				const unsigned char* mask = data + maskOffset + maskStride * (height - 1 - y);
				for (int x = 0; x < width; ++x)
				{
				unsigned char* pixel = rgba.data() + 4 * (size_t(y) * width + x);
				if (bits <= 8)
				{
					const int index = bits == 8 ? row[x] : bits == 4 ?
						((row[x / 2] >> (4 * (1 - x % 2))) & 15) :
						((row[x / 8] >> (7 - x % 8)) & 1);
					if (size_t(index) >= colors)
						return false;
					const unsigned char* color = data + palette + 4 * index;
					pixel[0] = color[2]; pixel[1] = color[1]; pixel[2] = color[0];
				}
				else
				{
					const unsigned char* color = row + (bits / 8) * x;
					pixel[0] = color[2]; pixel[1] = color[1]; pixel[2] = color[0];
					if (bits == 32)
					{
						pixel[3] = color[3];
						hasAlpha |= color[3] != 0;
					}
				}
				if (bits != 32)
					pixel[3] = (mask[x / 8] & (0x80 >> (x % 8))) ? 0 : 255;
			}
			}
			// Some 32-bit CUR files have an unused, entirely zero alpha channel.
			if (bits == 32 && !hasAlpha)
				for (int y = 0; y < height; ++y)
				{
					const unsigned char* mask = data + maskOffset + maskStride * (height - 1 - y);
					for (int x = 0; x < width; ++x)
						rgba[4 * (size_t(y) * width + x) + 3] =
							(mask[x / 8] & (0x80 >> (x % 8))) ? 0 : 255;
				}
			return true;
		}

		bool DecodeCursor(const unsigned char* data, size_t size, std::vector<unsigned char>& rgba,
			int& width, int& height, int& hotX, int& hotY)
		{
			if (size < 22 || CursorU16(data) != 0 || CursorU16(data + 2) != 2)
				return false;
			const size_t count = CursorU16(data + 4);
			if (!count || count > (size - 6) / 16)
				return false;
			const unsigned char* entry = data + 6;
			for (size_t i = 1; i < count; ++i)
			{
				const unsigned char* candidate = data + 6 + 16 * i;
				const int area = (candidate[0] ? candidate[0] : 256) * (candidate[1] ? candidate[1] : 256);
				const int best = (entry[0] ? entry[0] : 256) * (entry[1] ? entry[1] : 256);
				if (area > best)
					entry = candidate;
			}
			width = entry[0] ? entry[0] : 256;
			height = entry[1] ? entry[1] : 256;
			hotX = CursorU16(entry + 4);
			hotY = CursorU16(entry + 6);
			const size_t bytes = CursorU32(entry + 8);
			const size_t offset = CursorU32(entry + 12);
			if (hotX >= width || hotY >= height || offset > size || bytes > size - offset)
				return false;
			rgba.resize(size_t(width) * height * 4);
			const unsigned char* image = data + offset;
			static const unsigned char pngMagic[] = { 137, 80, 78, 71, 13, 10, 26, 10 };
			if (bytes >= 8 && std::memcmp(image, pngMagic, 8) == 0)
			{
				int pngW = 0, pngH = 0, channels = 0;
				stbi_uc* pixels = stbi_load_from_memory(image, int(bytes), &pngW, &pngH, &channels, 4);
				if (!pixels)
					return false;
				const bool valid = pngW == width && pngH == height;
				if (valid)
					std::memcpy(rgba.data(), pixels, rgba.size());
				stbi_image_free(pixels);
				return valid;
			}
			return DecodeCursorDib(image, bytes, width, height, rgba);
		}

		void GameMousePosition(SDL_Window* sw, float fx, float fy, int& x, int& y)
		{
			if (g_desktopFullscreen && g_gameWidth > 0 && g_gameHeight > 0)
			{
				int windowW = 0, windowH = 0;
				SDL_GetWindowSize(sw, &windowW, &windowH);
				const FullscreenLayout area = GetFullscreenLayout(g_gameWidth, g_gameHeight, windowW, windowH);
				if (area.w > 0 && area.h > 0)
				{
					x = int(std::floor((fx - area.x) * g_gameWidth / area.w));
					y = int(std::floor((fy - area.y) * g_gameHeight / area.h));
					return;
				}
			}
			// windowed: the window's points to the game's client size
			int cw = 0, ch = 0, windowW = 0, windowH = 0;
			SDL_GetWindowSize(sw, &windowW, &windowH);
			if (ClientSize(sw, cw, ch) && windowW > 0 && windowH > 0 && (cw != windowW || ch != windowH))
			{
				x = int(std::floor(fx * cw / windowW));
				y = int(std::floor(fy * ch / windowH));
				return;
			}
			x = static_cast<int>(fx);
			y = static_cast<int>(fy);
		}

		// the way back: game coordinates to the window's points (the cursor
		// warp of the camera drag)
		void WindowPointFromGame(SDL_Window* sw, int x, int y, float& fx, float& fy)
		{
			int windowW = 0, windowH = 0;
			SDL_GetWindowSize(sw, &windowW, &windowH);
			if (g_desktopFullscreen && g_gameWidth > 0 && g_gameHeight > 0)
			{
				const FullscreenLayout area = GetFullscreenLayout(g_gameWidth, g_gameHeight, windowW, windowH);
				if (area.w > 0 && area.h > 0)
				{
					fx = area.x + float(x) * area.w / g_gameWidth;
					fy = area.y + float(y) * area.h / g_gameHeight;
					return;
				}
			}
			int cw = 0, ch = 0;
			if (ClientSize(sw, cw, ch) && windowW > 0 && windowH > 0)
			{
				fx = float(x) * windowW / cw;
				fy = float(y) * windowH / ch;
				return;
			}
			fx = float(x);
			fy = float(y);
		}
#endif

		bool EnsureSDL()
		{
			if (g_sdlReady)
				return true;
			// the game decides about quitting (exit dialog) and captures the
			// mouse itself, as with the Win32 backend
			SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
			SDL_SetHint(SDL_HINT_MOUSE_AUTO_CAPTURE, "0");
			SDL_SetHint(SDL_HINT_IME_IMPLEMENTED_UI, "composition,candidates");
#if defined(__APPLE__)
			// No accent popup (press-and-hold) while a key is held in game;
			// only this program's own preference, the system setting stays as it is
			CFPreferencesSetAppValue(CFSTR("ApplePressAndHoldEnabled"), kCFBooleanFalse, kCFPreferencesCurrentApplication);
			CFPreferencesAppSynchronize(kCFPreferencesCurrentApplication);
#endif
			g_sdlReady = SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS);
			return g_sdlReady;
		}

		void Send(Window* w, Event& e)
		{
			if (w && w->m_sink)
				w->m_sink->OnPlatformEvent(e);
		}

		// DirectInput code (DIK_*) from SDL's raw Windows scan code (0xE0xx for
		// extended keys, Pause = 0xE046, NumLock = 0xE045)
		int KeyCode(Uint16 raw)
		{
			if (raw == 0xE045)
				return 0x45;	// DIK_NUMLOCK
			if (raw == 0xE046)
				return 0xC5;	// DIK_PAUSE
			return (raw & 0xFF) | ((raw & 0xFF00) ? 0x80 : 0);
		}

#ifndef _WIN32
		// Linux/macOS: raw is no PC scan code there. DIK_* from SDL's scan code;
		// the values never change.
		int KeyCodeFromScancode(SDL_Scancode sc)
		{
			if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z)
			{
				static const unsigned char s_letters[26] = {
					0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32,	// A..M
					0x31, 0x18, 0x19, 0x10, 0x13, 0x1F, 0x14, 0x16, 0x2F, 0x11, 0x2D, 0x15, 0x2C };	// N..Z
				return s_letters[sc - SDL_SCANCODE_A];
			}
			if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_0)
				return 0x02 + (sc - SDL_SCANCODE_1);	// 1..9, 0
			if (sc >= SDL_SCANCODE_F1 && sc <= SDL_SCANCODE_F10)
				return 0x3B + (sc - SDL_SCANCODE_F1);
			switch (sc)
			{
				case SDL_SCANCODE_ESCAPE: return 0x01;
				case SDL_SCANCODE_MINUS: return 0x0C;
				case SDL_SCANCODE_EQUALS: return 0x0D;
				case SDL_SCANCODE_BACKSPACE: return 0x0E;
				case SDL_SCANCODE_TAB: return 0x0F;
				case SDL_SCANCODE_LEFTBRACKET: return 0x1A;
				case SDL_SCANCODE_RIGHTBRACKET: return 0x1B;
				case SDL_SCANCODE_RETURN: return 0x1C;
				case SDL_SCANCODE_LCTRL: return 0x1D;
				case SDL_SCANCODE_SEMICOLON: return 0x27;
				case SDL_SCANCODE_APOSTROPHE: return 0x28;
				case SDL_SCANCODE_GRAVE: return 0x29;
				case SDL_SCANCODE_LSHIFT: return 0x2A;
				case SDL_SCANCODE_BACKSLASH: return 0x2B;
				case SDL_SCANCODE_COMMA: return 0x33;
				case SDL_SCANCODE_PERIOD: return 0x34;
				case SDL_SCANCODE_SLASH: return 0x35;
				case SDL_SCANCODE_RSHIFT: return 0x36;
				case SDL_SCANCODE_KP_MULTIPLY: return 0x37;
				case SDL_SCANCODE_LALT: return 0x38;
				case SDL_SCANCODE_SPACE: return 0x39;
				case SDL_SCANCODE_CAPSLOCK: return 0x3A;
				case SDL_SCANCODE_NUMLOCKCLEAR: return 0x45;
				case SDL_SCANCODE_SCROLLLOCK: return 0x46;
				case SDL_SCANCODE_KP_7: return 0x47;
				case SDL_SCANCODE_KP_8: return 0x48;
				case SDL_SCANCODE_KP_9: return 0x49;
				case SDL_SCANCODE_KP_MINUS: return 0x4A;
				case SDL_SCANCODE_KP_4: return 0x4B;
				case SDL_SCANCODE_KP_5: return 0x4C;
				case SDL_SCANCODE_KP_6: return 0x4D;
				case SDL_SCANCODE_KP_PLUS: return 0x4E;
				case SDL_SCANCODE_KP_1: return 0x4F;
				case SDL_SCANCODE_KP_2: return 0x50;
				case SDL_SCANCODE_KP_3: return 0x51;
				case SDL_SCANCODE_KP_0: return 0x52;
				case SDL_SCANCODE_KP_PERIOD: return 0x53;
				case SDL_SCANCODE_NONUSBACKSLASH: return 0x56;
				case SDL_SCANCODE_F11: return 0x57;
				case SDL_SCANCODE_F12: return 0x58;
				case SDL_SCANCODE_KP_ENTER: return 0x9C;
				case SDL_SCANCODE_RCTRL: return 0x9D;
				case SDL_SCANCODE_KP_DIVIDE: return 0xB5;
				case SDL_SCANCODE_PRINTSCREEN: return 0xB7;
				case SDL_SCANCODE_RALT: return 0xB8;
				case SDL_SCANCODE_PAUSE: return 0xC5;
				case SDL_SCANCODE_HOME: return 0xC7;
				case SDL_SCANCODE_UP: return 0xC8;
				case SDL_SCANCODE_PAGEUP: return 0xC9;
				case SDL_SCANCODE_LEFT: return 0xCB;
				case SDL_SCANCODE_RIGHT: return 0xCD;
				case SDL_SCANCODE_END: return 0xCF;
				case SDL_SCANCODE_DOWN: return 0xD0;
				case SDL_SCANCODE_PAGEDOWN: return 0xD1;
				case SDL_SCANCODE_INSERT: return 0xD2;
				case SDL_SCANCODE_DELETE: return 0xD3;
				case SDL_SCANCODE_LGUI: return 0xDB;
				case SDL_SCANCODE_RGUI: return 0xDC;
				case SDL_SCANCODE_APPLICATION: return 0xDD;
				default: return 0;
			}
		}

		// the edit fields' key (Windows VK_* values, 3.3); the number block
		// without NumLock works as arrows/Home/End/Delete like on Windows
		int VirtualKey(SDL_Keycode key, SDL_Keymod mod)
		{
			const bool numOff = (mod & SDL_KMOD_NUM) == 0;
			switch (key)
			{
				case SDLK_LEFT: return 0x25;
				case SDLK_UP: return 0x26;
				case SDLK_RIGHT: return 0x27;
				case SDLK_DOWN: return 0x28;
				case SDLK_HOME: return 0x24;
				case SDLK_END: return 0x23;
				case SDLK_DELETE: return 0x2E;
				case SDLK_ESCAPE: return 0x1B;
				case SDLK_RETURN: case SDLK_KP_ENTER: return 0x0D;
				case SDLK_TAB: return 0x09;
				case SDLK_BACKSPACE: return 0x08;
				case SDLK_KP_4: return numOff ? 0x25 : 0;
				case SDLK_KP_8: return numOff ? 0x26 : 0;
				case SDLK_KP_6: return numOff ? 0x27 : 0;
				case SDLK_KP_2: return numOff ? 0x28 : 0;
				case SDLK_KP_7: return numOff ? 0x24 : 0;
				case SDLK_KP_1: return numOff ? 0x23 : 0;
				case SDLK_KP_PERIOD: return numOff ? 0x2E : 0;
				default: return 0;
			}
		}

		// the control character Windows sends as WM_CHAR with this key
		// (Backspace, Enter, Tab, Esc, Ctrl+letter); typed text comes from
		// SDL_EVENT_TEXT_INPUT
		std::uint32_t ControlChar(SDL_Keycode key, SDL_Keymod mod)
		{
			switch (key)
			{
				case SDLK_BACKSPACE: return 8;
				case SDLK_TAB: return 9;
				case SDLK_RETURN: case SDLK_KP_ENTER: return 13;
				case SDLK_ESCAPE: return 27;
				default: break;
			}
			if ((mod & SDL_KMOD_CTRL) && !(mod & SDL_KMOD_ALT) && key >= SDLK_A && key <= SDLK_Z)
				return static_cast<std::uint32_t>(key - SDLK_A + 1);
			return 0;
		}
#endif

#ifdef _WIN32
		WNDPROC g_sdlProc = nullptr;

		LRESULT CALLBACK PreProcedure(HWND hWnd, UINT uiMsg, WPARAM wParam, LPARAM lParam)
		{
			Window* w = nullptr;
			for (auto& [ptr, sdl] : g_sdlWindows)
				if (ptr->m_native == hWnd)
					w = const_cast<Window*>(ptr);

			if (w)
			{
				switch (uiMsg)
				{
					case WM_SYSCOMMAND:
						if (wParam == SC_KEYMENU)
							return 0;
						break;

					// a typed character, as TextInput like the Win32 backend
					case WM_CHAR:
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
						Send(w, e);
						if (e.handled)
							return e.result;
						return DefWindowProc(hWnd, uiMsg, wParam, lParam);
					}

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
						return DefWindowProc(hWnd, uiMsg, wParam, lParam);
					}

					case WM_IME_SETCONTEXT:
						lParam &= ~(ISC_SHOWUICOMPOSITIONWINDOW | ISC_SHOWUIALLCANDIDATEWINDOW);
						return DefWindowProc(hWnd, uiMsg, wParam, lParam);

					case WM_KEYDOWN:
					{
						// the edit fields' key (VK_*) right at WM_KEYDOWN, before its
						// WM_CHAR, as with the Win32 backend; the game key itself
						// (DIK_*) comes from SDL_EVENT_KEY_DOWN
						Event e{ EventType::KeyDown };
						e.key = LOWORD(wParam);
						e.scancode = 0;
						Send(w, e);
						break;
					}

					case WM_SETCURSOR:
						if (LOWORD(lParam) == HTCLIENT)
						{
							Event e{ EventType::SetCursor };
							Send(w, e);
							if (e.handled)
								return TRUE;
						}
						break;
				}
			}
			return CallWindowProc(g_sdlProc, hWnd, uiMsg, wParam, lParam);
		}
#endif

		void Translate(const SDL_Event& ev)
		{
			if (ev.type == SDL_EVENT_QUIT)
				return;

			const SDL_WindowID id = ev.window.windowID;
			auto it = g_windows.find(id);
			if (it == g_windows.end())
				return;
			Window* w = it->second;

			switch (ev.type)
			{
				case SDL_EVENT_WINDOW_FOCUS_GAINED:
				case SDL_EVENT_WINDOW_FOCUS_LOST:
				{
					w->m_active = ev.type == SDL_EVENT_WINDOW_FOCUS_GAINED;
					Event e{ w->m_active ? EventType::Activated : EventType::Deactivated };
					Send(w, e);
					break;
				}

				case SDL_EVENT_WINDOW_RESIZED:
#ifdef __APPLE__
				case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
#endif
				case SDL_EVENT_WINDOW_MAXIMIZED:
				case SDL_EVENT_WINDOW_RESTORED:
				case SDL_EVENT_WINDOW_MINIMIZED:
				{
					Event e{ EventType::Resized };
					int cw = 0, ch = 0;
					SDL_GetWindowSize(g_sdlWindows[w], &cw, &ch);
					e.w = cw;
					e.h = ch;
					e.sizeState = ev.type == SDL_EVENT_WINDOW_MINIMIZED ? SizeState::Minimized
								: ev.type == SDL_EVENT_WINDOW_MAXIMIZED ? SizeState::Maximized : SizeState::Restored;
					Send(w, e);
					w->m_active = e.sizeState != SizeState::Minimized;
					w->m_visible = e.sizeState != SizeState::Minimized;
					break;
				}

				case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
				{
					Event e{ EventType::CloseRequested };
					Send(w, e);
					if (!e.handled)
						RequestQuit();
					break;
				}

				case SDL_EVENT_KEY_DOWN:
				case SDL_EVENT_KEY_UP:
				{
					Event e{ ev.type == SDL_EVENT_KEY_DOWN ? EventType::KeyDown : EventType::KeyUp };
					e.repeat = ev.key.repeat;
#ifdef _WIN32
					e.scancode = KeyCode(ev.key.raw);
					// the edit-field key already went out at WM_KEYDOWN
					e.system = true;
					Send(w, e);
#else
					// no WM_KEYDOWN/WM_CHAR here: the edit-field key goes with the
					// game key, then its control character, in the Windows order
					e.scancode = KeyCodeFromScancode(ev.key.scancode);
					e.key = ev.type == SDL_EVENT_KEY_DOWN ? VirtualKey(ev.key.key, ev.key.mod) : 0;
					e.system = e.key == 0;
					Send(w, e);
					if (ev.type == SDL_EVENT_KEY_DOWN)
						if (const std::uint32_t c = ControlChar(ev.key.key, ev.key.mod))
						{
							Event t{ EventType::TextInput };
							t.codeUnit = c;
							Send(w, t);
						}
#endif
					break;
				}

#ifndef _WIN32
				case SDL_EVENT_TEXT_INPUT:	// committed text (UTF-8), also from an input method
				{
					Event e{ EventType::TextInput };
					e.text = ev.text.text ? ev.text.text : "";
					if (!e.text.empty())
						Send(w, e);
					break;
				}
#endif

				case SDL_EVENT_MOUSE_BUTTON_DOWN:
				case SDL_EVENT_MOUSE_BUTTON_UP:
				{
					if (ev.button.button > SDL_BUTTON_RIGHT)
						break;
					Event e{ ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN ? EventType::MouseButtonDown : EventType::MouseButtonUp };
					e.button = ev.button.button == SDL_BUTTON_LEFT ? MouseButton::Left
							 : ev.button.button == SDL_BUTTON_MIDDLE ? MouseButton::Middle : MouseButton::Right;
#ifdef _WIN32
					e.x = static_cast<int>(ev.button.x);
					e.y = static_cast<int>(ev.button.y);
#else
					GameMousePosition(g_sdlWindows[w], ev.button.x, ev.button.y, e.x, e.y);
#endif
					Send(w, e);
					break;
				}

				case SDL_EVENT_MOUSE_WHEEL:
				{
					Event e{ EventType::MouseWheel };
					float y = ev.wheel.y;
					if (ev.wheel.direction == SDL_MOUSEWHEEL_FLIPPED)
						y = -y;
					e.wheel = static_cast<int>(y * 120.0f);
					Send(w, e);
					break;
				}
			}
		}
	}

	Window::~Window()
	{
		Destroy();
	}

	bool Window::Create(const WindowDesc& d, EventSink* sink)
	{
		Destroy();
		if (!EnsureSDL())
			return false;
		m_sink = sink;

		SDL_WindowFlags flags = SDL_WINDOW_HIDDEN;
#ifdef __APPLE__
		flags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
#endif
#ifdef _WIN32
		if (d.nativeStyle & WS_THICKFRAME)
			flags |= SDL_WINDOW_RESIZABLE;
		if ((d.nativeStyle & WS_POPUP) || !(d.nativeStyle & WS_CAPTION))
			flags |= SDL_WINDOW_BORDERLESS;
#endif
		SDL_Window* sw = SDL_CreateWindow(d.title, 640, 480, flags);
		if (!sw)
			return false;
#ifndef _WIN32
		int iconWidth = 0, iconHeight = 0, iconChannels = 0;
		stbi_uc* iconPixels = g_iconPng ? stbi_load_from_memory(g_iconPng, int(g_iconPngSize),
			&iconWidth, &iconHeight, &iconChannels, 4) : nullptr;
		if (iconPixels)
		{
			SDL_Surface* icon = SDL_CreateSurfaceFrom(iconWidth, iconHeight, SDL_PIXELFORMAT_RGBA32,
				iconPixels, iconWidth * 4);
			if (icon)
			{
				SDL_SetWindowIcon(sw, icon);
				SDL_DestroySurface(icon);
			}
			stbi_image_free(iconPixels);
		}
#endif
#ifdef _WIN32
		SDL_StopTextInput(sw);	// text input goes through the game's IME for now
#else
		SDL_StartTextInput(sw);	// typed text as on Windows (WM_CHAR is always on)
#endif

		g_sdlWindows[this] = sw;
		g_windows[SDL_GetWindowID(sw)] = this;
#ifdef _WIN32
		HWND h = static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(sw), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
		m_native = h;
		if (h)
		{
			if (d.nativeIcon)
			{
				SendMessage(h, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(d.nativeIcon));
				SendMessage(h, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(d.nativeIcon));
			}
			g_sdlProc = reinterpret_cast<WNDPROC>(SetWindowLongPtr(h, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(PreProcedure)));
		}
#else
		m_native = sw;
#endif
		return true;
	}

	void Window::Destroy()
	{
		auto it = g_sdlWindows.find(this);
		if (it == g_sdlWindows.end())
			return;
	#ifndef _WIN32
		ClearRelativeDrag(this, it->second);
		g_clientSize.erase(it->second);
	#endif
		g_windows.erase(SDL_GetWindowID(it->second));
#ifdef _WIN32
		if (m_native && g_sdlProc)
			SetWindowLongPtr(static_cast<HWND>(m_native), GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_sdlProc));
#endif
		SDL_DestroyWindow(it->second);
		g_sdlWindows.erase(it);
#ifndef _WIN32
		if (g_sdlWindows.empty())
			g_desktopFullscreen = false;
#endif
		m_native = nullptr;
		m_visible = false;
	}

	void Window::Show(bool visible)
	{
		m_visible = visible;
		if (visible)
			SDL_ShowWindow(g_sdlWindows[this]);
		else
			SDL_HideWindow(g_sdlWindows[this]);
	}

	void Window::SetTitle(const char* title) { SDL_SetWindowTitle(g_sdlWindows[this], title); }

	// geometry: on Windows the outer-frame semantics of the old code (window
	// position = frame, AdjustWindowRectEx for the client size) via the HWND
#ifdef _WIN32
	void Window::SetPosition(int x, int y)
	{
		SetWindowPos(static_cast<HWND>(m_native), nullptr, x, y, 0, 0, SWP_NOZORDER | SWP_NOSIZE);
	}

	void Window::SetSize(int w, int h)
	{
		HWND hw = static_cast<HWND>(m_native);
		SetWindowPos(hw, nullptr, 0, 0, w, h, SWP_NOZORDER | SWP_NOMOVE);
		RECT rc{};
		::GetClientRect(hw, &rc);
		SDL_SetWindowSize(g_sdlWindows[this], rc.right, rc.bottom);	// SDL keeps its own size and applies it on show
	}

	void Window::SetClientSize(int w, int h)
	{
		HWND hw = static_cast<HWND>(m_native);
		SDL_SetWindowSize(g_sdlWindows[this], w, h);	// SDL sizes are client sizes
		RECT rc;
		SetRect(&rc, 0, 0, w, h);
		AdjustWindowRectEx(&rc, GetWindowStyle(hw), GetMenu(hw) != nullptr, GetWindowExStyle(hw));
		MoveWindow(hw, 0, 0, rc.right - rc.left, rc.bottom - rc.top, FALSE);
	}

	void Window::SetBounds(int x, int y, int w, int h, bool topmost, bool show)
	{
		SetWindowPos(static_cast<HWND>(m_native), topmost ? HWND_TOP : nullptr, x, y, w, h, show ? SWP_SHOWWINDOW : 0);
	}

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
#else
	void Window::SetPosition(int x, int y) { SDL_SetWindowPosition(g_sdlWindows[this], x, y); }
	void Window::SetSize(int w, int h) { SDL_SetWindowSize(g_sdlWindows[this], w, h); }
	void Window::SetClientSize(int w, int h)
	{
		g_clientSize[g_sdlWindows[this]] = std::make_pair(w, h);
		SDL_SetWindowSize(g_sdlWindows[this], w, h);
		SDL_SetWindowPosition(g_sdlWindows[this], 0, 0);
	}
	void Window::SetBounds(int x, int y, int w, int h, bool topmost, bool show)
	{
		g_clientSize[g_sdlWindows[this]] = std::make_pair(w, h);
		SDL_SetWindowPosition(g_sdlWindows[this], x, y);
		SDL_SetWindowSize(g_sdlWindows[this], w, h);
		if (topmost)
			SDL_RaiseWindow(g_sdlWindows[this]);
		if (show)
			SDL_ShowWindow(g_sdlWindows[this]);
	}
	Rect Window::ClientRect() const
	{
		// The game's client size, also when the system made the
		// window smaller (the picture is stretched over it)
		int w = 0, h = 0;
		if (!ClientSize(g_sdlWindows.at(this), w, h))
			SDL_GetWindowSize(g_sdlWindows.at(this), &w, &h);
		return { 0, 0, w, h };
	}
	Rect Window::WindowRect() const
	{
		int x = 0, y = 0, w = 0, h = 0;
		SDL_GetWindowPosition(g_sdlWindows.at(this), &x, &y);
		SDL_GetWindowSize(g_sdlWindows.at(this), &w, &h);
		return { x, y, x + w, y + h };
	}
	// The camera drag (right button held) puts the cursor back to where
	// the drag began every frame, as Windows' SetCursorPos does. A real warp
	// on macOS holds the mouse still for a moment after each one (the system's
	// warp suppression), and the turn came in jerks. While the game warps, the
	// window is in relative mouse mode instead: the cursor stands still and
	// hidden, the mouse's moves since the last warp are added to where the
	// game put it. Reading the position any number of times a frame gives the
	// same answer. The drag ends when no mouse button is held any more (or
	// after a second without a warp): the mode goes off and the cursor stands
	// at the drag's point again. A slow frame does not end it.
	namespace
	{
		struct RelativeDrag
		{
			bool on = false;
			float x = 0, y = 0;		// where the game put the cursor (game coordinates)
			float dx = 0, dy = 0;	// the mouse's moves since then (game coordinates)
			Uint64 lastWarp = 0;
			bool relative = false;	// the window is in relative mode (else the cursor moves on, hidden)
		};
		std::map<const Window*, RelativeDrag> g_relativeDrag;
		const Uint64 RELATIVE_DRAG_END_MS = 1000;
		void ClearRelativeDrag(const Window* window, SDL_Window* sw)
		{
			auto it = g_relativeDrag.find(window);
			if (it == g_relativeDrag.end())
				return;
			if (it->second.on)
				SDL_SetWindowRelativeMouseMode(sw, false);
			g_relativeDrag.erase(it);
		}
	}
	void Window::MousePosition(int& x, int& y) const
	{
		SDL_Window* sw = g_sdlWindows.at(this);
		auto it = g_relativeDrag.find(this);
		if (it != g_relativeDrag.end() && it->second.on)
		{
			RelativeDrag& drag = it->second;
			float bx = 0, by = 0;
			const bool held = SDL_GetMouseState(&bx, &by) != 0;
			if (held && SDL_GetTicks() - drag.lastWarp <= RELATIVE_DRAG_END_MS)
			{
				float dx = 0, dy = 0;
				SDL_GetRelativeMouseState(&dx, &dy);
				int cw = 0, ch = 0, windowW = 0, windowH = 0;
				SDL_GetWindowSize(sw, &windowW, &windowH);
				if (ClientSize(sw, cw, ch) && windowW > 0 && windowH > 0)
				{
					dx = dx * cw / windowW;
					dy = dy * ch / windowH;
				}
				drag.dx += dx;
				drag.dy += dy;
				x = int(std::lround(drag.x + drag.dx));
				y = int(std::lround(drag.y + drag.dy));
				return;
			}
			// no warp for a while: the drag is over
			drag.on = false;
			if (drag.relative)
				SDL_SetWindowRelativeMouseMode(sw, false);
			float fx = 0, fy = 0;
			WindowPointFromGame(sw, int(drag.x), int(drag.y), fx, fy);
			SDL_WarpMouseInWindow(sw, fx, fy);
			x = int(drag.x);
			y = int(drag.y);
			return;
		}
		float fx = 0, fy = 0;
		SDL_GetMouseState(&fx, &fy);
		GameMousePosition(sw, fx, fy, x, y);
	}
	void Window::WarpMouse(int x, int y)
	{
		// Without it (SetCursorPos was an empty stub here) the turn
		// grew each frame and the camera spun round
		SDL_Window* sw = g_sdlWindows.at(this);
		RelativeDrag& drag = g_relativeDrag[this];
		if (!drag.on)
		{
			// without relative mode the moves are counted all the same; a
			// plain warp every frame left the turn standing (macOS keeps the
			// old position for a while after a warp: the camera went on
			// turning like a joystick)
			drag.relative = SDL_SetWindowRelativeMouseMode(sw, true);
			float dx = 0, dy = 0;
			SDL_GetRelativeMouseState(&dx, &dy);	// drop what came before
			drag.on = true;
		}
		drag.x = float(x);
		drag.y = float(y);
		drag.dx = drag.dy = 0;
		drag.lastWarp = SDL_GetTicks();
	}
	void Window::CaptureMouse() { if (m_captureCount++ == 0) SDL_CaptureMouse(true); }
	void Window::ReleaseMouse() { if (--m_captureCount == 0) SDL_CaptureMouse(false); }
	bool Window::HasMouseCapture() const { return m_captureCount > 0; }
	void Window::SetNativeCursor(void* cursor)
	{
		if (cursor)
		{
			SDL_SetCursor(static_cast<SDL_Cursor*>(cursor));
			SDL_ShowCursor();
		}
		else
			SDL_HideCursor();
	}
#endif

#ifndef _WIN32
	void SetAppIcon(const unsigned char* png, std::size_t size)
	{
		g_iconPng = png;
		g_iconPngSize = size;
	}
	void SetCursorResources(const CursorResource* resources, std::size_t count)
	{
		g_cursorResources = resources;
		g_cursorResourceCount = count;
	}

	void* CreateGameCursor(int resourceID)
	{
		if (!EnsureSDL())
			return nullptr;
		for (std::size_t i = 0; i < g_cursorResourceCount; ++i)
		{
			const CursorResource& resource = g_cursorResources[i];
			if (resource.id != resourceID)
				continue;
			std::vector<unsigned char> rgba;
			int width = 0, height = 0, hotX = 0, hotY = 0;
			if (!DecodeCursor(resource.data, resource.size, rgba, width, height, hotX, hotY))
				return nullptr;
			SDL_Surface* surface = SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_RGBA32,
				rgba.data(), width * 4);
			if (!surface)
				return nullptr;
			SDL_Surface* retina = SDL_ScaleSurface(surface, width * 2, height * 2,
				SDL_SCALEMODE_NEAREST);
			if (!retina)
			{
				SDL_DestroySurface(surface);
				return nullptr;
			}
			const bool added = SDL_AddSurfaceAlternateImage(surface, retina);
			SDL_DestroySurface(retina);
			if (!added)
			{
				SDL_DestroySurface(surface);
				return nullptr;
			}
			SDL_Cursor* cursor = SDL_CreateColorCursor(surface, hotX, hotY);
			SDL_DestroySurface(surface);
			return cursor;
		}
		return nullptr;
	}

	void DestroyGameCursor(void* cursor)
	{
		if (cursor)
		{
			if (SDL_GetCursor() == cursor)
				SDL_SetCursor(SDL_GetDefaultCursor());
			SDL_DestroyCursor(static_cast<SDL_Cursor*>(cursor));
		}
	}
#endif

	void Window::Minimize() { SDL_MinimizeWindow(g_sdlWindows[this]); }

	// Text input: as long as the game's Windows IME draws composition and
	// candidates itself, SDL's text input stays off and these keep the state
	// only (same as the Win32 backend); later SDL_StartTextInput & co.
	void Window::StartTextInput() { m_textInput = true; }
	void Window::StopTextInput() { m_textInput = false; }

	void Window::SetTextInputRect(const Rect& area, int cursor)
	{
		m_textInputArea = area;
		m_textInputCursor = cursor;
#ifndef _WIN32
		// where the system's input method shows its window
		const SDL_Rect r{ area.left, area.top, area.right - area.left, area.bottom - area.top };
		SDL_SetTextInputArea(g_sdlWindows[this], &r, cursor);
#endif
	}

	// The game loop asks HasPendingEvents and then either PumpEvent or one frame
	// (Process). SDL can produce events on every pump (e.g. expose while the
	// window is not drawn yet), so PumpEvent handles the whole queue at once and
	// the next HasPendingEvents yields one frame to the game before pumping again.
	namespace { bool g_frameDue = false; }

	bool HasPendingEvents()
	{
		if (!g_sdlReady)
			return false;
		if (g_frameDue)
		{
			g_frameDue = false;
			return false;
		}
		SDL_PumpEvents();
		return g_quit || SDL_HasEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
	}

	bool PumpEvent()
	{
		if (g_quit || !g_sdlReady)
			return false;
		SDL_Event ev;
		while (SDL_PollEvent(&ev))
		{
			if (ev.type == SDL_EVENT_QUIT)
			{
				g_quit = true;
				return false;
			}
			Translate(ev);
			if (g_quit)
				return false;
		}
		g_frameDue = true;
		return true;
	}

	void RequestQuit()
	{
		SDL_Event ev{};
		ev.type = SDL_EVENT_QUIT;
		SDL_PushEvent(&ev);
	}

	void SetNativeInstance(void* instance) { g_instance = instance; }
	void* NativeInstance() { return g_instance; }

	int ScreenWidth()
	{
		EnsureSDL();
		const SDL_DisplayMode* m = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
		return m ? m->w : 0;
	}

	int ScreenHeight()
	{
		EnsureSDL();
		const SDL_DisplayMode* m = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
		return m ? m->h : 0;
	}

#ifdef _WIN32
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
#else
	void SetDisplayMode(int w, int h, int)
	{
		g_gameWidth = w;
		g_gameHeight = h;
		for (const auto& [window, sw] : g_sdlWindows)
		{
			if (SDL_GetWindowFlags(sw) & SDL_WINDOW_FULLSCREEN)
				g_desktopFullscreen = true;
			else
			{
				SDL_SetWindowFullscreenMode(sw, nullptr);
				if (SDL_SetWindowFullscreen(sw, true))
					g_desktopFullscreen = true;
			}
		}
	}

	void RestoreDisplayMode()
	{
		g_desktopFullscreen = false;
		for (const auto& [window, sw] : g_sdlWindows)
			SDL_SetWindowFullscreen(sw, false);
	}
#endif

	namespace Clock
	{
		std::uint64_t Nanoseconds() { return SDL_GetTicksNS(); }
		std::uint32_t Milliseconds() { return static_cast<std::uint32_t>(SDL_GetTicks()); }
	}

	namespace Paths
	{
		std::string BasePath()
		{
			const char* p = SDL_GetBasePath();
			std::string s = p ? p : "./";
			for (auto& c : s)
				if (c == '\\')
					c = '/';
			return s;
		}

		std::string PrefPath()
		{
			char* p = SDL_GetPrefPath(nullptr, AppName().c_str());
			std::string s = p ? p : BasePath();
			static bool s_bMigrated = false;
			if (p && !s_bMigrated)
			{
				s_bMigrated = true;
				if (Detail::App().onUserFolder)
					Detail::App().onUserFolder(s);
			}
			SDL_free(p);
			for (auto& c : s)
				if (c == '\\')
					c = '/';
			return s;
		}
	}

	std::string MachineId()
	{
#ifdef _WIN32
		char value[128] = {};
		DWORD size = sizeof(value) - 1;
		HKEY key;
		if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Cryptography", 0, KEY_READ | KEY_WOW64_64KEY, &key) == ERROR_SUCCESS)
		{
			RegQueryValueExA(key, "MachineGuid", nullptr, nullptr, reinterpret_cast<LPBYTE>(value), &size);
			RegCloseKey(key);
		}
		return value;
#elif defined(__APPLE__)
		// The hardware UUID (System Information "Hardware UUID"); macOS
		// has no /etc/machine-id
		std::string id;
		io_service_t service = IOServiceGetMatchingService(MACH_PORT_NULL, IOServiceMatching("IOPlatformExpertDevice"));
		if (service)
		{
			CFTypeRef uuid = IORegistryEntryCreateCFProperty(service, CFSTR(kIOPlatformUUIDKey), kCFAllocatorDefault, 0);
			IOObjectRelease(service);
			if (uuid)
			{
				char buf[64] = {};
				if (CFGetTypeID(uuid) == CFStringGetTypeID() && CFStringGetCString(static_cast<CFStringRef>(uuid), buf, sizeof(buf), kCFStringEncodingUTF8))
					id = buf;
				CFRelease(uuid);
			}
		}
		return id;
#else
		std::string id;
		if (SDL_IOStream* f = SDL_IOFromFile("/etc/machine-id", "r"))
		{
			char buf[64] = {};
			const size_t n = SDL_ReadIO(f, buf, sizeof(buf) - 1);
			SDL_CloseIO(f);
			id.assign(buf, n);
			while (!id.empty() && (id.back() == '\n' || id.back() == '\r'))
				id.pop_back();
		}
		return id;
#endif
	}

	std::string ClipboardText()
	{
		char* p = SDL_GetClipboardText();
		std::string s = p ? p : "";
		SDL_free(p);
		return s;
	}

	bool SetClipboardText(const std::string& utf8)
	{
		return SDL_SetClipboardText(utf8.c_str());
	}

	bool OpenURL(const std::string& url)
	{
		if (url.compare(0, 7, "http://") != 0 && url.compare(0, 8, "https://") != 0)
			return false;
		return SDL_OpenURL(url.c_str());
	}
}
