// SPDX-License-Identifier: MIT
// Offline test of CrashHandlerPosix.cpp: a child crashes on purpose, the parent checks crashlog.txt
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <csignal>
#include <string>
#include <unistd.h>
#include <sys/wait.h>
namespace Platform { void InstallCrashHandler(const char * version); }
int main()
{
	char dir[] = "/tmp/m2crashXXXXXX";
	if (!mkdtemp(dir)) return 2;
	const int sigs[] = { SIGSEGV, SIGABRT };
	for (int sig : sigs)
	{
		const pid_t pid = fork();
		if (pid == 0)
		{
			if (chdir(dir)) _exit(3);
			Platform::InstallCrashHandler("crash-test");
			if (sig == SIGSEGV) *static_cast<volatile int *>(nullptr) = 1; else abort();
			_exit(0);
		}
		int st = 0; waitpid(pid, &st, 0);
		if (!WIFSIGNALED(st) || WTERMSIG(st) != sig) { puts("FAIL: child did not die by the original signal"); return 1; }
	}
	std::string path = std::string(dir) + "/crashlog.txt", txt; char b[512]; size_t n;
	FILE * fp = fopen(path.c_str(), "r");
	if (!fp) { puts("FAIL: no crashlog.txt"); return 1; }
	while ((n = fread(b, 1, sizeof(b), fp)) > 0) txt.append(b, n);
	fclose(fp);
	if (txt.find("exception SIGSEGV") == std::string::npos || txt.find("exception SIGABRT") == std::string::npos
		|| txt.find("version ") == std::string::npos || txt.find("  #00 0x") == std::string::npos)
	{ printf("FAIL: content\n%s\n", txt.c_str()); return 1; }
	remove(path.c_str()); rmdir(dir);
	puts("OK");
	return 0;
}
