/* SPDX-License-Identifier: MIT */
/* Counting semaphore that works where unnamed POSIX semaphores do not (macOS). */
#ifndef M2NATIVE_SYNC_H
#define M2NATIVE_SYNC_H

#include "platform_switch.h"

#if !defined(M2_OS_WINDOWS)
#include <pthread.h>
#endif

M2_EXTERN_C_BEGIN

typedef struct m2_sem {
#if defined(M2_OS_WINDOWS)
    void *handle;
#else
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    unsigned int count;
    int open;
#endif
} m2_sem;

/* Returns 0 on success. The initial count is `initial`. */
int m2_sem_init(m2_sem *s, unsigned int initial);
/* Wakes all waiters; later waits return 1 at once. Must precede m2_sem_destroy while threads may wait. */
void m2_sem_close(m2_sem *s);
void m2_sem_destroy(m2_sem *s);
/* Blocks until the count is positive and takes one: returns 0. Returns 1 if the semaphore is closed. */
int m2_sem_wait(m2_sem *s);
/* Non-blocking variant: 0 if a unit was taken, 1 otherwise. */
int m2_sem_trywait(m2_sem *s);
/* Adds `count` units and wakes waiters. Returns 0 on success. */
int m2_sem_post(m2_sem *s, unsigned int count);

M2_EXTERN_C_END

#endif
