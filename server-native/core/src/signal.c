/* SPDX-License-Identifier: MIT */
#include "m2native/signal.h"

#if defined(M2_OS_WINDOWS)

int m2_signal_install(const m2_signal_config *cfg) { (void) cfg; return 0; }
void m2_signal_timer_enable(int seconds) { (void) seconds; }
void m2_signal_timer_disable(void) {}

#else

#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

#if defined(__APPLE__) || (defined(__GLIBC__) && !defined(__ANDROID__))
#include <execinfo.h>
#define M2_HAVE_BACKTRACE 1
#endif

#define DEFAULT_CRASH_FILE "crash.txt"
#define DEFAULT_WATCHDOG_SECONDS 30

static m2_signal_config config;
static char crash_path[256] = DEFAULT_CRASH_FILE;
static volatile sig_atomic_t crash_running;
static volatile sig_atomic_t shutdown_seen;

/* Crash handler: only async-signal-safe calls. backtrace() is warmed up in install because its
 * first call allocates, and a fault inside malloc would leave the handler waiting on that lock. */

static size_t put_str(char *out, size_t at, size_t cap, const char *s)
{
    while (*s && at + 1 < cap)
        out[at++] = *s++;
    return at;
}

static size_t put_int(char *out, size_t at, size_t cap, long v)
{
    char tmp[24];
    int n = 0;
    unsigned long u = v < 0 ? (unsigned long) -v : (unsigned long) v;

    do {
        tmp[n++] = (char) ('0' + u % 10);
        u /= 10;
    } while (u && n < (int) sizeof(tmp));
    if (v < 0 && at + 1 < cap)
        out[at++] = '-';
    while (n > 0 && at + 1 < cap)
        out[at++] = tmp[--n];
    return at;
}

static const char *signal_name(int sig)
{
    static const struct { int number; const char *text; } names[] = {
        {SIGSEGV, "Segmentation fault"}, {SIGBUS, "Bus error"}, {SIGFPE, "Arithmetic exception"},
        {SIGILL, "Illegal instruction"}, {SIGABRT, "Abort"},
    };
    size_t i;

    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
        if (names[i].number == sig)
            return names[i].text;
    return "signal";
}

static void on_crash(int sig)
{
    char head[160];
    size_t len = 0;
    int fd;
#if defined(M2_HAVE_BACKTRACE)
    void *frames[64];
    int n;
#endif

    if (crash_running) {
        /* a fault inside the handler, or in a second thread at the same time: end now */
        signal(sig, SIG_DFL);
        raise(sig);
        _exit(128 + sig);
    }
    crash_running = 1;
    signal(SIGALRM, SIG_DFL);
    alarm(10); /* ends the process should the handler get stuck */

    len = put_str(head, len, sizeof(head), "=== fatal signal ");
    len = put_int(head, len, sizeof(head), sig);
    len = put_str(head, len, sizeof(head), " (");
    len = put_str(head, len, sizeof(head), signal_name(sig));
    len = put_str(head, len, sizeof(head), "), pid ");
    len = put_int(head, len, sizeof(head), (long) getpid());
    len = put_str(head, len, sizeof(head), " ===\n");
    /* The header goes out first with async-signal-safe calls only. backtrace() is not on the POSIX list of
     * safe functions; it runs afterwards as a best effort, and the alarm above ends the process if it hangs. */
    fd = open(crash_path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd >= 0 && write(fd, head, len) < 0) {}
    if (write(2, head, len) < 0) {}
#if defined(M2_HAVE_BACKTRACE)
    n = backtrace(frames, 64);
    if (fd >= 0)
        backtrace_symbols_fd(frames, n, fd);
    backtrace_symbols_fd(frames, n, 2);
#endif
    if (fd >= 0)
        close(fd);
    signal(sig, SIG_DFL);
    raise(sig);
}

static void on_shutdown(int sig)
{
    static const char first[] = "shutdown signal received, shutting down\n";
    static const char again[] = "second shutdown signal: ending the process now\n";

    (void) sig;
    if (shutdown_seen) {
        if (write(2, again, sizeof(again) - 1) < 0) {}
        _exit(1);
    }
    shutdown_seen = 1;
    if (config.shutdown_flag)
        *config.shutdown_flag = 1;
    if (write(2, first, sizeof(first) - 1) < 0) {}
}

static void on_child(int sig)
{
    (void) sig;
    while (waitpid(-1, NULL, WNOHANG) > 0) {}
}

static void on_watchdog(int sig)
{
    (void) sig;
    if (!config.heartbeat)
        return;
    if (*config.heartbeat == 0) {
        if (config.on_stall)
            config.on_stall();
        if (config.abort_on_stall && *config.abort_on_stall)
            abort();
    } else {
        *config.heartbeat = 0;
    }
}

static void on_user1(int sig)
{
    (void) sig;
    if (config.on_user1)
        config.on_user1();
}

static void set_handler(int sig, void (*fn)(int))
{
    struct sigaction sa;

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = fn;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    sigaction(sig, &sa, NULL);
}

void m2_signal_timer_enable(int seconds)
{
    struct itimerval t;

    t.it_interval.tv_sec = seconds;
    t.it_interval.tv_usec = 0;
    t.it_value = t.it_interval;
    setitimer(ITIMER_VIRTUAL, &t, NULL);
}

void m2_signal_timer_disable(void)
{
    m2_signal_timer_enable(0);
}

int m2_signal_install(const m2_signal_config *cfg)
{
    if (cfg)
        config = *cfg;
    if (config.crash_file && config.crash_file[0] && strlen(config.crash_file) < sizeof(crash_path)) {
        strcpy(crash_path, config.crash_file);
    }
    if (config.heartbeat) {
        m2_signal_timer_enable(config.watchdog_seconds > 0 ? config.watchdog_seconds : DEFAULT_WATCHDOG_SECONDS);
        set_handler(SIGVTALRM, on_watchdog);
    }
    set_handler(SIGHUP, on_shutdown);
    set_handler(SIGINT, on_shutdown);
    set_handler(SIGTERM, on_shutdown);
    set_handler(SIGCHLD, on_child);
    set_handler(SIGPIPE, SIG_IGN);
    set_handler(SIGALRM, SIG_IGN);
    set_handler(SIGUSR1, on_user1);
#if defined(M2_HAVE_BACKTRACE)
    {
        void *warm[2];

        backtrace(warm, 2);
    }
#endif
    set_handler(SIGSEGV, on_crash);
    set_handler(SIGBUS, on_crash);
    set_handler(SIGFPE, on_crash);
    set_handler(SIGILL, on_crash);
    set_handler(SIGABRT, on_crash);
    return 0;
}

#endif
