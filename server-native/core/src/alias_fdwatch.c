/* SPDX-License-Identifier: MIT */
/*
 * Exports the fdwatch function names used by game servers of this kind on top of m2_poll,
 * so an engine's own fdwatch source file can be dropped from its build (integration point ES1).
 * Types are opaque here: an FDWATCH pointer is an m2_poll pointer.
 */
#include "m2native/poll.h"

#include <stddef.h>

#if !defined(M2_POLL_WSAPOLL)

#include <sys/time.h>

M2_EXTERN_C_BEGIN

void *fdwatch_new(int nfiles) { return m2_poll_new(nfiles); }
void fdwatch_delete(void *fdw) { m2_poll_delete((m2_poll *) fdw); }
void fdwatch_clear_fd(void *fdw, int fd) { m2_poll_forget((m2_poll *) fdw, fd); }
void fdwatch_del_fd(void *fdw, int fd) { m2_poll_remove((m2_poll *) fdw, fd); }

void fdwatch_add_fd(void *fdw, int fd, void *client_data, int rw, int oneshot)
{
    m2_poll_add((m2_poll *) fdw, fd, client_data, rw, oneshot);
}

/* A NULL timeout polls without waiting, as in the original. */
int fdwatch(void *fdw, struct timeval *timeout)
{
    long long us = timeout ? (long long) timeout->tv_sec * 1000000 + timeout->tv_usec : 0;

    return m2_poll_wait((m2_poll *) fdw, us);
}

int fdwatch_check_event(void *fdw, int fd, unsigned int idx) { return m2_poll_check((m2_poll *) fdw, fd, idx); }
void fdwatch_clear_event(void *fdw, int fd, unsigned int idx) { m2_poll_clear_event((m2_poll *) fdw, fd, idx); }
void *fdwatch_get_client_data(void *fdw, unsigned int idx) { return m2_poll_event_data((m2_poll *) fdw, idx); }
int fdwatch_get_ident(void *fdw, unsigned int idx) { return m2_poll_event_fd((m2_poll *) fdw, idx); }
int fdwatch_get_buffer_size(void *fdw, int fd) { return m2_poll_buffer_space((m2_poll *) fdw, fd); }

M2_EXTERN_C_END

#endif
