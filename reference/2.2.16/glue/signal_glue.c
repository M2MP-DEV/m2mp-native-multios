/* SPDX-License-Identifier: MIT */
/* Maps the engine's signal_setup interface (libthecore) onto the m2native core. */
#define __LIBTHECORE__
#include "stdafx.h"

#if !defined(__WIN32__)

#include <m2native/signal.h>

static void on_stall(void)
{
    sys_err("CHECKPOINT shutdown: tics did not updated.");
}

static void on_user1(void)
{
    core_dump();
}

void signal_setup(void)
{
    m2_signal_config cfg;

    memset(&cfg, 0, sizeof(cfg));
    cfg.shutdown_flag = &shutdowned;
    cfg.heartbeat = &tics;
    cfg.abort_on_stall = &bCheckpointCheck;
    cfg.on_stall = on_stall;
    cfg.on_user1 = on_user1;
    cfg.watchdog_seconds = 30;
    m2_signal_install(&cfg);
}

void signal_timer_disable(void)
{
    m2_signal_timer_disable();
}

void signal_timer_enable(int sec)
{
    m2_signal_timer_enable(sec);
}

#endif
