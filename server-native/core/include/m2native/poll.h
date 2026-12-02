/* SPDX-License-Identifier: MIT */
/*
 * Readiness polling with the semantics of the fdwatch interface used by
 * MMO game servers: one event record per (descriptor, direction), level
 * triggered, optional one-shot write interest, per-descriptor client data.
 * Backends: kqueue (macOS, BSD), epoll (Linux), WSAPoll (Windows). On Windows the
 * descriptors are SOCKET handles cast to int and nfiles must exceed the highest handle value.
 */
#ifndef M2NATIVE_POLL_H
#define M2NATIVE_POLL_H

#include "platform_switch.h"

M2_EXTERN_C_BEGIN

typedef struct m2_poll m2_poll;

/* Interest bits for m2_poll_add; m2_poll_check returns one of READ, WRITE, EOF or 0. */
enum {
    M2_POLL_NONE = 0,
    M2_POLL_READ = 1,
    M2_POLL_WRITE = 2,
    M2_POLL_WRITE_ONESHOT = 4,
    M2_POLL_EOF = 8
};

/* Creates a poller for descriptors 0..nfiles-1. Returns NULL on failure. */
m2_poll *m2_poll_new(int nfiles);
void m2_poll_delete(m2_poll *p);

/* Called with a short message on misuse (descriptor out of range, kernel errors). Optional. */
void m2_poll_set_error_hook(void (*hook)(const char *message));

/* Adds interest rw (M2_POLL_READ or M2_POLL_WRITE). Ignored if already set.
 * oneshot: the write interest is dropped after its first event. */
void m2_poll_add(m2_poll *p, int fd, void *client_data, int rw, int oneshot);
/* Removes all interest of fd from the kernel and forgets its client data. */
void m2_poll_remove(m2_poll *p, int fd);
/* Forgets client data and interest without a kernel call (descriptor already closed). */
void m2_poll_forget(m2_poll *p, int fd);

/* Waits for events; returns their count (indexes 0..n-1), or -1 with errno set.
 * timeout_us < 0 blocks, 0 returns at once. */
int m2_poll_wait(m2_poll *p, long long timeout_us);

/* Answers for event index idx and descriptor fd: M2_POLL_READ, M2_POLL_WRITE,
 * M2_POLL_EOF, or 0 when the event is not for fd or was cleared. */
int m2_poll_check(m2_poll *p, int fd, unsigned int idx);
/* Invalidates event idx if it belongs to fd. */
void m2_poll_clear_event(m2_poll *p, int fd, unsigned int idx);
int m2_poll_event_fd(const m2_poll *p, unsigned int idx);
void *m2_poll_event_data(const m2_poll *p, unsigned int idx);
/* Free send-buffer space of fd in bytes: from this round's write event, else queried from the kernel. */
int m2_poll_buffer_space(m2_poll *p, int fd);

M2_EXTERN_C_END

#endif
