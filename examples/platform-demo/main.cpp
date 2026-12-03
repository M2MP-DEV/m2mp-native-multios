// SPDX-License-Identifier: MIT
// platform-demo: the client platform layer on its own. One window whose events are printed, the clock, the program and
// user folders, a settings file, a worker thread and a TCP echo through Platform::Net. The same code runs on Windows
// (Win32 backend), macOS and Linux (SDL3 backend): there is no system switch in this file.
//
//   platform-demo                          window; events on the console, Esc or closing the window ends it
//   platform-demo --echo 127.0.0.1:7000    also sends a line to an echo server and checks the answer
//   platform-demo --selftest [--echo ...]  checks every part once without waiting for input; "platform-demo ok"
#include <Net.h>
#include <Platform.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace
{
	int g_failures = 0;

	void Check(bool ok, const char* what)
	{
		std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
		if (!ok)
			++g_failures;
	}

	const char* EventName(Platform::EventType t)
	{
		using T = Platform::EventType;
		switch (t)
		{
			case T::CloseRequested: return "close requested";
			case T::Activated: return "activated";
			case T::Deactivated: return "deactivated";
			case T::Resized: return "resized";
			case T::MoveSizeEnd: return "move/size end";
			case T::KeyDown: return "key down";
			case T::KeyUp: return "key up";
			case T::MouseButtonDown: return "mouse down";
			case T::MouseButtonUp: return "mouse up";
			case T::MouseWheel: return "wheel";
			case T::SetCursor: return "set cursor";
			case T::TextInput: return "text";
			case T::TextEditing: return "text editing";
			case T::TextEditingCandidates: return "candidates";
			case T::Native: return "native";
		}
		return "?";
	}

	class Printer : public Platform::EventSink
	{
		public:
			bool quiet = false;
			int events = 0;

			void OnPlatformEvent(Platform::Event& e) override
			{
				++events;
				if (e.type == Platform::EventType::Native || e.type == Platform::EventType::SetCursor)
					return;
				if (!quiet)
				{
					std::printf("event %-14s key=%d scancode=0x%02x x=%d y=%d w=%d h=%d wheel=%d text=\"%s\"\n",
						EventName(e.type), e.key, e.scancode, e.x, e.y, e.w, e.h, e.wheel, e.text.c_str());
					std::fflush(stdout);
				}
				const bool escape = e.type == Platform::EventType::KeyDown && e.key == 0x1B;	// VK_ESCAPE
				if (e.type == Platform::EventType::CloseRequested || escape)
					Platform::RequestQuit();
			}
	};

	// "host:port" with a dotted IPv4 host
	bool SplitAddress(const std::string& text, std::string& host, unsigned short& port)
	{
		const std::size_t colon = text.rfind(':');
		if (colon == std::string::npos || colon == 0 || colon + 1 >= text.size())
			return false;
		const long value = std::strtol(text.c_str() + colon + 1, nullptr, 10);
		if (value <= 0 || value > 65535)
			return false;
		host = text.substr(0, colon);
		port = static_cast<unsigned short>(value);
		return true;
	}

	// sends one line to an echo server and expects the same bytes back, all non-blocking with a time limit
	bool Echo(const std::string& address)
	{
		std::string host;
		unsigned short port = 0;
		unsigned char addr[32];
		int addrLen = 0;
		if (!SplitAddress(address, host, port) || !(addrLen = Platform::Net::Ipv4Address(host.c_str(), port, addr, sizeof(addr))))
		{
			std::printf("echo: %s is not an address like 127.0.0.1:7000\n", address.c_str());
			return false;
		}
		const Platform::Net::Socket s = Platform::Net::OpenTcp();
		if (s == Platform::Net::c_InvalidSocket)
			return false;
		bool ok = Platform::Net::ConnectStart(s, reinterpret_cast<const sockaddr*>(addr), addrLen);
		bool writable = false;
		ok = ok && Platform::Net::Wait(s, nullptr, &writable, 3000000) && writable;

		const std::string line = "m2native platform-demo echo\n";
		std::size_t sent = 0;
		std::string answer;
		const std::uint64_t until = Platform::Clock::Nanoseconds() + 3000000000ull;
		while (ok && answer.size() < line.size() && Platform::Clock::Nanoseconds() < until)
		{
			if (sent < line.size())
			{
				const int n = Platform::Net::Send(s, line.data() + sent, static_cast<int>(line.size() - sent));
				if (n > 0)
					sent += static_cast<std::size_t>(n);
				else if (n < 0 && !Platform::Net::LastErrorWouldBlock())
					ok = false;
			}
			bool readable = false;
			if (ok && Platform::Net::Wait(s, &readable, nullptr, 100000) && readable)
			{
				char buffer[256];
				const int n = Platform::Net::Recv(s, buffer, sizeof(buffer));
				if (n > 0)
					answer.append(buffer, static_cast<std::size_t>(n));
				else if (n == 0 || !Platform::Net::LastErrorWouldBlock())
					ok = false;
			}
		}
		Platform::Net::Close(s);
		return ok && answer == line;
	}

	void SelfTest(const std::string& echo)
	{
		const std::uint64_t t0 = Platform::Clock::Nanoseconds();
		const std::uint32_t m0 = Platform::Clock::Milliseconds();
		const std::uint64_t t1 = Platform::Clock::Nanoseconds();
		Check(t1 >= t0, "clock is monotonic");
		(void)m0;

		const std::string base = Platform::Paths::BasePath();
		Check(!base.empty() && base.back() == '/', "program folder ends with '/'");
		const std::string pref = Platform::Paths::PrefPath();
		Check(!pref.empty() && pref.back() == '/', "user folder ends with '/'");

		const std::string file = pref + "platform-demo-selftest.cfg";
		Platform::Settings out;
		out.Set("name", "demo value");
		out.SetInt("width", 1024);
		Platform::Settings in;
		Check(out.Save(file) && in.Load(file) && in.Get("name") == "demo value" && in.GetInt("width") == 1024,
			"settings file round trip");
		std::remove(file.c_str());

		std::atomic<int> wakes{0};
		Platform::Worker worker;
		bool started = worker.Start([&wakes] { ++wakes; });
		worker.Signal();
		const std::uint64_t until = Platform::Clock::Nanoseconds() + 2000000000ull;
		while (started && wakes.load() == 0 && Platform::Clock::Nanoseconds() < until)
		{
		}
		Check(started && wakes.load() > 0 && worker.Stop(2000), "worker thread wakes and stops");

		Printer printer;
		printer.quiet = true;
		Platform::Window window;
		Platform::WindowDesc desc;
		desc.title = "m2native platform demo";
		const bool created = window.Create(desc, &printer);
		if (created)
		{
			window.SetClientSize(640, 360);
			window.Show(true);
			window.SetTitle("m2native platform demo (self test)");
			for (int i = 0; i < 1000 && Platform::HasPendingEvents(); ++i)
				Platform::PumpEvent();
			window.Destroy();
		}
		Check(created, "window created, shown and closed");

		if (!echo.empty())
			Check(Echo(echo), "TCP echo through Platform::Net");
	}
}

int main(int argc, char** argv)
{
	bool selftest = false;
	std::string echo;
	for (int i = 1; i < argc; ++i)
	{
		if (std::strcmp(argv[i], "--selftest") == 0)
			selftest = true;
		else if (std::strcmp(argv[i], "--echo") == 0 && i + 1 < argc)
			echo = argv[++i];
		else
		{
			std::printf("usage: %s [--selftest] [--echo host:port]\n", argv[0]);
			return 2;
		}
	}
	Platform::SetAppIdentity("m2native-platform-demo");
	if (!Platform::Net::Startup())
	{
		std::printf("network start failed\n");
		return 1;
	}

	if (selftest)
	{
		SelfTest(echo);
		Platform::Net::Cleanup();
		std::printf(g_failures ? "platform-demo: %d check(s) failed\n" : "platform-demo ok\n", g_failures);
		return g_failures ? 1 : 0;
	}

	if (!echo.empty())
		Check(Echo(echo), "TCP echo through Platform::Net");

	Printer printer;
	Platform::Window window;
	Platform::WindowDesc desc;
	desc.title = "m2native platform demo - Esc ends";
	if (!window.Create(desc, &printer))
	{
		std::printf("no window could be created\n");
		Platform::Net::Cleanup();
		return 1;
	}
	window.SetClientSize(800, 450);
	window.Show(true);
	window.StartTextInput();
	std::printf("screen %dx%d; type, click or scroll in the window, Esc ends\n", Platform::ScreenWidth(), Platform::ScreenHeight());
	while (Platform::PumpEvent())
	{
	}
	window.Destroy();
	Platform::Net::Cleanup();
	std::printf("%d events\n", printer.events);
	return g_failures ? 1 : 0;
}
