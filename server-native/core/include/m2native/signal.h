/* SPDX-License-Identifier: MIT */
/*
 * Signal setup for a server process: orderly shutdown, crash report, watchdog.
 * The handlers use only async-signal-safe calls. On Windows m2_signal_install
 * is a no-op that returns 0.
 */
#ifndef M2NATIVE_SIGNAL_H
#define M2NATIVE_SIGNAL_H

#include "platform_switch.h"

M2_EXTERN_C_BEGIN

typedef struct m2_signal_config {
    /* Set to 1 on SIGHUP, SIGINT or SIGTERM; a second such signal ends the process at once. */
    volatile int *shutdown_flag;
    /* Main loop counter. The watchdog (SIGVTALRM on CPU time) finds it still 0 when the loop
     * stalled; otherwise it resets it to 0. NULL disables the watchdog. */
    volatile int *heartbeat;
    /* If non-NULL and *abort_on_stall != 0, a stalled loop calls abort(). */
    const int *abort_on_stall;
    /* Called from the watchdog handler on a stall. Optional. */
    void (*on_stall)(void);
    /* Called on SIGUSR1. Optional. */
    void (*on_user1)(void);
    /* Crash report file, appended; NULL means "crash.txt" in the working directory. */
    const char *crash_file;
    /* Watchdog period in CPU seconds; 0 means 30. */
    int watchdog_seconds;
} m2_signal_config;

/* Installs the handlers. Copies the configuration; the pointed-to variables must outlive the process. */
int m2_signal_install(const m2_signal_config *cfg);
void m2_signal_timer_enable(int seconds);
void m2_signal_timer_disable(void);

M2_EXTERN_C_END

#endif
