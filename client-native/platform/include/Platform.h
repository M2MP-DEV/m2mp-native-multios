// SPDX-License-Identifier: MIT
#pragma once
// Platform layer of m2native: window, events, clock, paths, settings, network.
//
// The engine talks to the operating system only through this header: window,
// input events, clock, paths, settings and machine id. The game code (CMSWindow,
// CMSApplication, CPythonApplication) are adapters on top of it and never see a
// window procedure. Backends: Win32 (PlatformWin32.cpp, today's behaviour) and
// SDL3 (planned, same interface; SDL_SetWindowsMessageHook keeps the Windows
// IME bridge working until text input moves to SDL_EVENT_TEXT_*).
//
// Text input: typed characters arrive as TextInput, separate from KeyDown, like
// SDL_EVENT_TEXT_INPUT. A running IME composition arrives as TextEditing and
// its candidate list as TextEditingCandidates (SDL_EVENT_TEXT_EDITING and
// SDL_EVENT_TEXT_EDITING_CANDIDATES). The Win32 backend sends TextInput for
// plain characters (WM_CHAR); composition and candidates still go to the
// Windows IME bridge as Native messages, so it does not send the two editing
// events yet.
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <map>
#include <vector>

namespace Platform
{
	enum class EventType
	{
		CloseRequested,		// the user closes the window (system button, Alt+F4)
		Activated,			// the application gets the focus
		Deactivated,		// the application loses the focus
		Resized,			// client size changed: w, h, sizeState
		MoveSizeEnd,		// the user stopped moving/sizing the window
		KeyDown,			// key: virtual-key code (VK_*); scancode: DirectInput code (DIK_*),
							// the key table of the Python UI; repeat, system (Alt/F10 keys)
		KeyUp,
		MouseButtonDown,	// button, x, y (client coordinates)
		MouseButtonUp,
		MouseWheel,			// wheel: delta in 1/120 notches
		SetCursor,			// the backend asks for the cursor; handled = the game set it
		TextInput,			// committed text: text (UTF-8) and codeUnit; also the control
							// characters Backspace (8), Tab (9), Enter (13), Esc (27)
		TextEditing,		// IME composition: text (UTF-8), editStart/editLength (cursor or
							// selection inside text, in code points); empty text ends it
		TextEditingCandidates,	// IME candidate list: candidates, selectedCandidate, horizontal
		Native,				// a raw system message for the Windows IME bridge (msg/wparam/lparam)
	};

	enum class MouseButton { Left, Middle, Right };
	enum class SizeState { Restored, Minimized, Maximized, Other };

	struct Event
	{
		EventType type;
		int x = 0, y = 0;
		int w = 0, h = 0;
		int key = 0;
		int scancode = 0;		// PC set-1 scan code, +0x80 for extended keys = DIK_* value
		bool repeat = false;
		bool system = false;
		int wheel = 0;
		MouseButton button = MouseButton::Left;
		SizeState sizeState = SizeState::Restored;

		// TextInput / TextEditing / TextEditingCandidates
		std::string text;				// UTF-8
		std::uint32_t codeUnit = 0;		// TextInput of one character: the backend's code unit
										// (Win32: the WM_CHAR byte in the input code page)
		int editStart = 0;				// TextEditing: cursor, editLength > 0 = selection
		int editLength = 0;
		std::vector<std::string> candidates;	// TextEditingCandidates, UTF-8
		int selectedCandidate = -1;
		bool horizontal = false;

		// Native (Windows only): the message, its parameters and the result the
		// window procedure returns when the game handled it. TextInput from Win32
		// also carries the WM_CHAR lparam (repeat count, scan code) and uses
		// result/handled the same way.
		unsigned msg = 0;
		std::uintptr_t wparam = 0;
		std::intptr_t lparam = 0;
		std::intptr_t result = 0;
		bool handled = false;
	};

	class EventSink
	{
		public:
			virtual ~EventSink() = default;
			virtual void OnPlatformEvent(Event& e) = 0;
	};

	struct Rect { int left = 0, top = 0, right = 0, bottom = 0; };

	struct WindowDesc
	{
		const char* title = "";
		unsigned long nativeStyle = 0;		// Win32: WS_* (kept for the existing window modes)
		unsigned long nativeClassStyle = 0;	// Win32: CS_*
		int brush = 4;						// Win32: stock brush (BLACK_BRUSH)
		void* nativeIcon = nullptr;			// Win32: HICON
		int cursorResource = 32512;			// Win32: cursor resource id (IDC_ARROW)
	};

	class Window
	{
		public:
			Window() = default;
			~Window();
			Window(const Window&) = delete;
			Window& operator=(const Window&) = delete;

			bool Create(const WindowDesc& desc, EventSink* sink);
			void Destroy();

			void Show(bool visible);
			void SetTitle(const char* title);
			void SetPosition(int x, int y);
			void SetSize(int w, int h);					// outer size
			void SetClientSize(int w, int h);			// inner size, the window moves to 0,0
			void SetBounds(int x, int y, int w, int h, bool topmost, bool show);
			void Minimize();

			Rect ClientRect() const;
			Rect WindowRect() const;
			void MousePosition(int& x, int& y) const;	// client coordinates
			void WarpMouse(int x, int y);				// puts the cursor at client coordinates (SetCursorPos)
			bool IsActive() const { return m_active; }
			bool IsVisible() const { return m_visible; }

			void CaptureMouse();						// counted, like SetCapture/ReleaseCapture pairs
			void ReleaseMouse();
			bool HasMouseCapture() const;

			void SetNativeCursor(void* cursor);			// Win32: HCURSOR, nullptr hides it

			// Text input (SDL_StartTextInput/StopTextInput/SetTextInputArea). The
			// area is the edit field's cursor in client coordinates, where the
			// system may place its composition or candidate window.
			// Win32: the application's own IME code still switches the input
			// context itself and draws composition and candidates, so these only
			// keep the state.
			void StartTextInput();
			void StopTextInput();
			bool IsTextInputActive() const { return m_textInput; }
			void SetTextInputRect(const Rect& area, int cursor);

			void* NativeHandle() const { return m_native; }	// Win32: HWND (Direct3D 9 needs it)

			// internal: the backend's message handler
			void* m_native = nullptr;
			EventSink* m_sink = nullptr;
			bool m_active = false;
			bool m_visible = false;
			int m_captureCount = 0;
			bool m_textInput = true;		// Win32 windows receive text from the start
			Rect m_textInputArea;
			int m_textInputCursor = 0;
	};

	// Event loop. HasPendingEvents never blocks; PumpEvent handles one queued
	// event (blocks when none is queued) and returns false once quit was requested.
	bool HasPendingEvents();
	bool PumpEvent();
	void RequestQuit();

	void SetNativeInstance(void* instance);		// Win32: HINSTANCE of the EXE (icons, cursors)
	void* NativeInstance();
#ifndef _WIN32
	// SDL3: the application hands over its window icon and cursor images
	// before the first window is created (see docs/api/platform.md).
	// Both calls only keep the pointers: the data must stay valid for the
	// life of the process (static arrays).
	// Icon: PNG file bytes. Cursors: Windows .cur file bytes, one per id.
	struct CursorResource { int id; const unsigned char* data; std::size_t size; };
	void SetAppIcon(const unsigned char* png, std::size_t size);
	void SetCursorResources(const CursorResource* resources, std::size_t count);

	// SDL3: create/free a game cursor from a registered cursor resource.
	void* CreateGameCursor(int resourceID);
	void DestroyGameCursor(void* cursor);
#endif

	int ScreenWidth();
	int ScreenHeight();

	// exclusive display mode for the old full-screen mode (Win32: ChangeDisplaySettings)
	void SetDisplayMode(int w, int h, int bpp);
	void RestoreDisplayMode();

	namespace Clock
	{
		std::uint64_t Nanoseconds();	// monotonic, since an arbitrary start
		std::uint32_t Milliseconds();	// monotonic, wraps like timeGetTime
	}

	// Application identity (optional, SDL3 backend and SecretStore on every system,
	// Win32 backend for the per-user folder). Call once at start-up, before the
	// first call that needs a path or a secret.
	//   name         folder below the per-user directory (%APPDATA%, ~/Library/Application Support,
	//                ~/.config) and name of the stored-secret service; default "m2native"
	//   onUserFolder called once with the per-user folder, before the layer first uses it
	//                (for example to move files from an older folder name); may be null
	namespace Detail
	{
		struct AppIdentity
		{
			std::string name = "m2native";
			void (*onUserFolder)(const std::string& dir) = nullptr;
		};
		inline AppIdentity& App() { static AppIdentity s_app; return s_app; }
	}
	inline void SetAppIdentity(const char* name, void (*onUserFolder)(const std::string& dir) = nullptr)
	{
		if (name && name[0])
			Detail::App().name = name;
		Detail::App().onUserFolder = onUserFolder;
	}
	inline const std::string& AppName() { return Detail::App().name; }

	namespace Paths
	{
		std::string BasePath();			// folder of the executable, ends with '/'
		std::string PrefPath();			// per-user folder for settings and logs, ends with '/'
	}

	// Background thread that wakes once per Signal() and runs onWake (C++
	// threads, the same on every system). Stop() wakes it, waits up to
	// timeoutMs for it to finish and lets it go when it does not.
	class Worker
	{
		public:
			Worker();
			~Worker();
			Worker(const Worker&) = delete;
			Worker& operator=(const Worker&) = delete;

			bool Start(std::function<void()> onWake);
			void Signal();
			bool Stop(unsigned timeoutMs);		// true: the thread has ended
			bool IsRunning() const;
		private:
			struct State;
			std::shared_ptr<State> m_state;
	};

	// Stable id of this machine (Windows: MachineGuid, macOS: IOPlatformUUID,
	// Linux: /etc/machine-id), empty if unknown
	std::string MachineId();

#if !defined(_WIN32)
	// Crash log (CrashHandlerPosix.cpp): fatal signals append the signal, the
	// build date, `version` and a stack to crashlog.txt in the working directory.
	// `version` is copied (at most 63 characters); call once at start-up.
	void InstallCrashHandler(const char* version);

	// Extension (SecretStore.cpp): a small secret sealed under a key
	// the system keeps for this user (macOS keychain, Linux owner-only key
	// file); Windows uses DPAPI instead. Empty / false = not possible here.
	std::string ProtectSecret(const std::string& plain);
	bool UnprotectSecret(const std::string& blob, std::string& out);
	void WipeString(std::string& s);
#endif

	// Text on the system clipboard as UTF-8, empty if there is none
	std::string ClipboardText();
	// Extension: puts UTF-8 text on the system clipboard
	bool SetClipboardText(const std::string& utf8);

	// Extension: opens an http(s) address in the system's browser;
	// anything else is refused
	bool OpenURL(const std::string& url);

	// Settings in a key=value text file instead of the registry
	class Settings
	{
		public:
			bool Load(const std::string& path);
			bool Save(const std::string& path) const;
			std::string Get(const std::string& key, const std::string& def = "") const;
			int GetInt(const std::string& key, int def = 0) const;
			void Set(const std::string& key, const std::string& value);
			void SetInt(const std::string& key, int value);
		private:
			std::map<std::string, std::string> m_values;
	};
}
