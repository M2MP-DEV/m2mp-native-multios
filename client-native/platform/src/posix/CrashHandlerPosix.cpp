// SPDX-License-Identifier: MIT
// Crash log for macOS and Linux (Windows applications use their own handler).
// sigaction on an alternate stack; the handler
// uses only async-signal-safe calls (open/write/close, backtrace() after a
// warm-up call, backtrace_symbols_fd, sigaction, raise/kill). It appends the
// same header and "#NN address symbol" lines as Windows to crashlog.txt in the
// working directory (the application can move it aside at the
// next start and offer it for a report),
// then restores the default action and raises the signal again.
#if !defined(_WIN32)
#include <csignal>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <unistd.h>
#include <execinfo.h>


namespace
{
	const int c_aiSignals[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT };
	char s_abAltStack[64 * 1024];
	volatile sig_atomic_t s_iInHandler = 0;
	char s_acVersion[64] = "m2native-client";

	void Put(int fd, const char * s) { if (fd >= 0) { const ssize_t r = write(fd, s, strlen(s)); (void)r; } }

	void PutNum(int fd, unsigned long long v, int base, int minDigits)
	{
		char b[24]; int n = 0;
		do { b[n++] = "0123456789abcdef"[v % base]; v /= base; } while (v && n < 23);
		while (n < minDigits && n < 23) b[n++] = '0';
		char o[24]; for (int i = 0; i < n; ++i) o[i] = b[n - 1 - i];
		if (fd >= 0) { const ssize_t r = write(fd, o, n); (void)r; }
	}

	const char * SignalName(int sig)
	{
		switch (sig)
		{
		case SIGSEGV: return "SIGSEGV"; case SIGBUS: return "SIGBUS"; case SIGILL: return "SIGILL";
		case SIGFPE: return "SIGFPE"; case SIGABRT: return "SIGABRT"; default: return "SIG?";
		}
	}

	// the date without localtime (not async-signal-safe): UTC civil time from the epoch
	void PutDate(int fd, long long t)
	{
		long long days = t / 86400, rem = t % 86400;
		long long z = days + 719468, era = z / 146097, doe = z - era * 146097;
		long long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, y = yoe + era * 400;
		long long doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
		long long d = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9;
		if (m <= 2) ++y;
		PutNum(fd, y, 10, 4); Put(fd, "-"); PutNum(fd, m, 10, 2); Put(fd, "-"); PutNum(fd, d, 10, 2); Put(fd, " ");
		PutNum(fd, rem / 3600, 10, 2); Put(fd, ":"); PutNum(fd, rem / 60 % 60, 10, 2); Put(fd, ":"); PutNum(fd, rem % 60, 10, 2);
	}

	void Handler(int sig, siginfo_t * pInfo, void *)
	{
		if (!s_iInHandler)
		{
			s_iInHandler = 1;
			const int fd = open("crashlog.txt", O_WRONLY | O_CREAT | O_APPEND, 0644);
			if (fd >= 0)
			{
				Put(fd, "=== ");
				PutDate(fd, static_cast<long long>(time(nullptr)));
				Put(fd, " exception "); Put(fd, SignalName(sig));
				Put(fd, " ("); PutNum(fd, static_cast<unsigned>(sig), 10, 1); Put(fd, ") at 0x");
				PutNum(fd, reinterpret_cast<uintptr_t>(pInfo ? pInfo->si_addr : nullptr), 16, 8);
				Put(fd, " version "); Put(fd, s_acVersion); Put(fd, " build " __DATE__ " " __TIME__ "\n");
				void * apFrames[48];
				const int n = backtrace(apFrames, 48);
				for (int i = 0; i < n; ++i)
				{
					Put(fd, "  #"); PutNum(fd, i, 10, 2); Put(fd, " 0x"); PutNum(fd, reinterpret_cast<uintptr_t>(apFrames[i]), 16, 8); Put(fd, " ");
					backtrace_symbols_fd(&apFrames[i], 1, fd);	// writes "symbol\n" style text
				}
				close(fd);
			}
		}
		struct sigaction kDefault;
		memset(&kDefault, 0, sizeof(kDefault));
		kDefault.sa_handler = SIG_DFL;
		sigemptyset(&kDefault.sa_mask);
		sigaction(sig, &kDefault, nullptr);
		raise(sig);	// fatal synchronous signals are re-delivered when the handler returns anyway
	}
}

namespace Platform
{
void InstallCrashHandler(const char * version)
{
	if (version && version[0])
	{
		strncpy(s_acVersion, version, sizeof(s_acVersion) - 1);
		s_acVersion[sizeof(s_acVersion) - 1] = '\0';
	}
	void * apWarm[2];
	backtrace(apWarm, 2);	// loads the unwinder now, not inside the handler
	stack_t kStack;
	kStack.ss_sp = s_abAltStack; kStack.ss_size = sizeof(s_abAltStack); kStack.ss_flags = 0;
	sigaltstack(&kStack, nullptr);
	struct sigaction kAct;
	memset(&kAct, 0, sizeof(kAct));
	kAct.sa_sigaction = Handler;
	kAct.sa_flags = SA_SIGINFO | SA_ONSTACK;
	sigemptyset(&kAct.sa_mask);
	for (int sig : c_aiSignals)
		sigaction(sig, &kAct, nullptr);
}
}
#endif
