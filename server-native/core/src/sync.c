/* SPDX-License-Identifier: MIT */
#include "m2native/sync.h"

#if defined(M2_OS_WINDOWS)

#include <windows.h>

int m2_sem_init(m2_sem *s, unsigned int initial)
{
    s->handle = CreateSemaphoreA(NULL, (LONG) initial, 0x7fffffff, NULL);
    return s->handle ? 0 : -1;
}

void m2_sem_close(m2_sem *s)
{
    if (s->handle) {
        CloseHandle((HANDLE) s->handle);
        s->handle = NULL;
    }
}

void m2_sem_destroy(m2_sem *s) { m2_sem_close(s); }

int m2_sem_wait(m2_sem *s)
{
    return (s->handle && WaitForSingleObject((HANDLE) s->handle, INFINITE) == WAIT_OBJECT_0) ? 0 : 1;
}

int m2_sem_trywait(m2_sem *s)
{
    return (s->handle && WaitForSingleObject((HANDLE) s->handle, 0) == WAIT_OBJECT_0) ? 0 : 1;
}

int m2_sem_post(m2_sem *s, unsigned int count)
{
    return (s->handle && ReleaseSemaphore((HANDLE) s->handle, (LONG) count, NULL)) ? 0 : -1;
}

#else

int m2_sem_init(m2_sem *s, unsigned int initial)
{
    if (pthread_mutex_init(&s->mutex, NULL) != 0)
        return -1;
    if (pthread_cond_init(&s->cond, NULL) != 0) {
        pthread_mutex_destroy(&s->mutex);
        return -1;
    }
    s->count = initial;
    s->open = 1;
    return 0;
}

void m2_sem_close(m2_sem *s)
{
    pthread_mutex_lock(&s->mutex);
    s->open = 0;
    s->count = 0;
    pthread_cond_broadcast(&s->cond);
    pthread_mutex_unlock(&s->mutex);
}

void m2_sem_destroy(m2_sem *s)
{
    pthread_cond_destroy(&s->cond);
    pthread_mutex_destroy(&s->mutex);
}

int m2_sem_wait(m2_sem *s)
{
    int result = 0;

    pthread_mutex_lock(&s->mutex);
    while (s->open && s->count == 0)
        pthread_cond_wait(&s->cond, &s->mutex);
    if (!s->open)
        result = 1;
    else
        s->count--;
    pthread_mutex_unlock(&s->mutex);
    return result;
}

int m2_sem_trywait(m2_sem *s)
{
    int result = 1;

    pthread_mutex_lock(&s->mutex);
    if (s->open && s->count > 0) {
        s->count--;
        result = 0;
    }
    pthread_mutex_unlock(&s->mutex);
    return result;
}

int m2_sem_post(m2_sem *s, unsigned int count)
{
    pthread_mutex_lock(&s->mutex);
    if (!s->open) {
        pthread_mutex_unlock(&s->mutex);
        return -1;
    }
    s->count += count;
    if (count == 1)
        pthread_cond_signal(&s->cond);
    else
        pthread_cond_broadcast(&s->cond);
    pthread_mutex_unlock(&s->mutex);
    return 0;
}

#endif
