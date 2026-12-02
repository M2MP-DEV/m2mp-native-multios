/* SPDX-License-Identifier: MIT */
#include "m2native/poll.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(M2_POLL_KQUEUE) || defined(M2_POLL_EPOLL) || defined(M2_POLL_WSAPOLL)

#if defined(M2_POLL_WSAPOLL)
/* Windows: descriptors are SOCKET handles passed as int. Winsock hands out small handle values (multiples of 4),
 * so nfiles must be larger than the highest socket handle in use; larger values are reported as out of range. */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#if defined(M2_POLL_KQUEUE)
#include <sys/event.h>
#elif defined(M2_POLL_EPOLL)
#include <sys/epoll.h>
#include <sys/ioctl.h>
#include <linux/sockios.h>
#endif

#define IDLE_INTEREST (M2_POLL_READ | M2_POLL_WRITE)

typedef struct {
    int ident;
    int filter; /* M2_POLL_READ or M2_POLL_WRITE */
    int eof;
    int data;
} poll_event;

struct m2_poll {
    int handle;
    int nfiles;
    poll_event *events; /* capacity nfiles * 2 */
    int nevents;
    int *write_index;   /* fd -> index of its write event this round, -1 if none */
    void **client_data;
    int *interest;
#if defined(M2_POLL_EPOLL)
    unsigned int *armed;
    struct epoll_event *raw;
#elif defined(M2_POLL_WSAPOLL)
    WSAPOLLFD *pfds;    /* compact list of the descriptors with interest */
    int npfds;
    int *slot;          /* fd -> index in pfds, -1 if not listed */
#else
    struct kevent *raw;
#endif
};

static void (*error_hook)(const char *);

void m2_poll_set_error_hook(void (*hook)(const char *message))
{
    error_hook = hook;
}

static void report(const char *fmt, int value)
{
    char text[96];

    if (!error_hook)
        return;
    snprintf(text, sizeof(text), fmt, value);
    error_hook(text);
}

static void push_event(m2_poll *p, int fd, int filter, int eof, int data)
{
    poll_event *e;

    if (p->nevents >= p->nfiles * 2)
        return;
    e = &p->events[p->nevents];
    e->ident = fd;
    e->filter = filter;
    e->eof = eof;
    e->data = data;
    if (filter == M2_POLL_WRITE)
        p->write_index[fd] = p->nevents;
    p->nevents++;
}

/* Free space in the send buffer as the kernel sees it right now. */
#if defined(M2_POLL_WSAPOLL)
/* Winsock cannot tell how much of the send buffer is in use; the buffer size is the upper bound. */
static int send_space(int fd)
{
    int sndbuf = 0;
    int len = (int) sizeof(sndbuf);

    if (getsockopt((SOCKET) fd, SOL_SOCKET, SO_SNDBUF, (char *) &sndbuf, &len) != 0)
        return 0;
    return sndbuf > 0 ? sndbuf : 0;
}
#else
static int send_space(int fd)
{
    int sndbuf = 0;
    int queued = 0;
    socklen_t len = sizeof(sndbuf);

    if (getsockopt(fd, SOL_SOCKET, SO_SNDBUF, (char *) &sndbuf, &len) < 0)
        return 0;
#if defined(M2_POLL_EPOLL)
    if (ioctl(fd, SIOCOUTQ, &queued) < 0)
        return 0;
    sndbuf /= 2; /* Linux reports twice the usable size */
#elif defined(SO_NWRITE)
    len = sizeof(queued);
    if (getsockopt(fd, SOL_SOCKET, SO_NWRITE, &queued, &len) < 0)
        return 0;
#endif
    return sndbuf > queued ? sndbuf - queued : 0;
}
#endif

/* ---- backend ---- */

#if defined(M2_POLL_KQUEUE)

static int backend_open(m2_poll *p)
{
    p->handle = kqueue();
    if (p->handle < 0)
        return -1;
    p->raw = (struct kevent *) calloc((size_t) p->nfiles, sizeof(struct kevent));
    return p->raw ? 0 : -1;
}

static void backend_close(m2_poll *p)
{
    if (p->handle >= 0)
        close(p->handle);
    free(p->raw);
}

static void change(m2_poll *p, int fd, int filter, unsigned short flags)
{
    struct kevent k;

    EV_SET(&k, (uintptr_t) fd, filter, flags, 0, 0, NULL);
    /* a failure here means the descriptor is already closed or was never added */
    if (kevent(p->handle, &k, 1, NULL, 0, NULL) < 0 && !(flags & EV_DELETE) && errno != EBADF)
        report("kevent change failed, errno %d", errno);
}

static void backend_update(m2_poll *p, int fd, int oldrw, int newrw, int oneshot)
{
    int added = newrw & ~oldrw;
    int removed = oldrw & ~newrw;

    if (added & M2_POLL_READ)
        change(p, fd, EVFILT_READ, EV_ADD);
    if (added & M2_POLL_WRITE)
        change(p, fd, EVFILT_WRITE, (unsigned short) (oneshot ? (EV_ADD | EV_ONESHOT) : EV_ADD));
    if (removed & M2_POLL_READ)
        change(p, fd, EVFILT_READ, EV_DELETE);
    if (removed & M2_POLL_WRITE)
        change(p, fd, EVFILT_WRITE, EV_DELETE);
}

static int backend_wait(m2_poll *p, long long timeout_us)
{
    struct timespec ts;
    int n, i;

    if (timeout_us >= 0) {
        ts.tv_sec = (time_t) (timeout_us / 1000000);
        ts.tv_nsec = (long) (timeout_us % 1000000) * 1000;
    }
    n = kevent(p->handle, NULL, 0, p->raw, p->nfiles, timeout_us >= 0 ? &ts : NULL);
    if (n < 0)
        return -1;
    for (i = 0; i < n; ++i) {
        const struct kevent *k = &p->raw[i];
        int fd = (int) k->ident;
        int filter = k->filter == EVFILT_READ ? M2_POLL_READ : k->filter == EVFILT_WRITE ? M2_POLL_WRITE : 0;
        int eof = (k->flags & (EV_EOF | EV_ERROR)) != 0;
        int data = (k->flags & EV_ERROR) ? 0 : (k->data > 0x7fffffff ? 0x7fffffff : (int) k->data);

        if (fd < 0 || fd >= p->nfiles) {
            report("descriptor %d out of range in event", fd);
            continue;
        }
        if (filter)
            push_event(p, fd, filter, eof, data);
    }
    return 0;
}

#elif defined(M2_POLL_WSAPOLL)

static int backend_open(m2_poll *p)
{
    WSADATA wsa;

    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0)
        return -1;
    p->handle = 0; /* marks Winsock as started, see backend_close */
    p->pfds = (WSAPOLLFD *) calloc((size_t) p->nfiles, sizeof(WSAPOLLFD));
    p->slot = (int *) malloc(sizeof(int) * (size_t) p->nfiles);
    if (p->slot)
        memset(p->slot, 0xff, sizeof(int) * (size_t) p->nfiles);
    return (p->pfds && p->slot) ? 0 : -1;
}

static void backend_close(m2_poll *p)
{
    free(p->pfds);
    free(p->slot);
    if (p->handle == 0)
        WSACleanup();
}

/* Drops fd from the list (swap with the last entry). */
static void backend_unlist(m2_poll *p, int fd)
{
    int at = p->slot[fd];

    if (at < 0)
        return;
    p->npfds--;
    if (at != p->npfds) {
        p->pfds[at] = p->pfds[p->npfds];
        p->slot[(int) p->pfds[at].fd] = at;
    }
    p->slot[fd] = -1;
}

static void backend_update(m2_poll *p, int fd, int oldrw, int newrw, int oneshot)
{
    SHORT want = 0;

    (void) oldrw;
    (void) oneshot; /* dropped by m2_poll_wait */
    if (newrw & M2_POLL_READ)
        want |= POLLRDNORM;
    if (newrw & M2_POLL_WRITE)
        want |= POLLWRNORM; /* POLLHUP must not be requested, WSAPoll rejects it; it is reported anyway */
    if (!want) {
        backend_unlist(p, fd);
        return;
    }
    if (p->slot[fd] < 0) {
        p->slot[fd] = p->npfds;
        p->pfds[p->npfds].fd = (SOCKET) fd;
        p->npfds++;
    }
    p->pfds[p->slot[fd]].events = want;
    p->pfds[p->slot[fd]].revents = 0;
}

/* 1 if a readable socket has been closed by the peer: Winsock reports a plain FIN as readable only. */
static int peer_closed(int fd)
{
    char c;
    int n = recv((SOCKET) fd, &c, 1, MSG_PEEK);
    int err;

    if (n > 0)
        return 0;
    if (n == 0)
        return 1;
    err = WSAGetLastError();
    /* a listening socket is "readable" for a pending connection and cannot be peeked */
    return !(err == WSAEWOULDBLOCK || err == WSAENOTCONN || err == WSAEMSGSIZE || err == WSAEINVAL);
}

static int backend_wait(m2_poll *p, long long timeout_us)
{
    int ms = timeout_us < 0 ? -1 : (timeout_us > 2000000000LL * 1000 ? 2000000000 : (int) ((timeout_us + 999) / 1000));
    int n, i;

    if (p->npfds == 0) {
        /* WSAPoll fails with WSAEINVAL on an empty list: just wait out the timeout */
        Sleep(ms < 0 ? INFINITE : (DWORD) ms);
        return 0;
    }
    n = WSAPoll(p->pfds, (ULONG) p->npfds, ms);
    if (n == SOCKET_ERROR) {
        errno = WSAGetLastError() == WSAEINTR ? EINTR : EINVAL;
        return -1;
    }
    for (i = 0; i < p->npfds && n > 0; ++i) {
        SHORT rev = p->pfds[i].revents;
        int fd = (int) p->pfds[i].fd;
        int eof;

        if (!rev)
            continue;
        n--;
        if (fd < 0 || fd >= p->nfiles)
            continue;
        /* POLLERR/POLLHUP/POLLNVAL cover failed connects and resets */
        eof = (rev & (POLLERR | POLLHUP | POLLNVAL)) != 0;
        if (!eof && (rev & POLLRDNORM) && (p->interest[fd] & M2_POLL_READ))
            eof = peer_closed(fd);
        if ((p->interest[fd] & M2_POLL_READ) && (rev & (POLLRDNORM | POLLERR | POLLHUP | POLLNVAL)))
            push_event(p, fd, M2_POLL_READ, eof, 0);
        if ((p->interest[fd] & M2_POLL_WRITE) && (rev & (POLLWRNORM | POLLERR | POLLHUP | POLLNVAL)))
            push_event(p, fd, M2_POLL_WRITE, eof, send_space(fd));
    }
    return 0;
}

#else /* epoll */

static unsigned int wanted_mask(int interest)
{
    unsigned int m = 0;

    if (interest & M2_POLL_READ)
        m |= EPOLLIN | EPOLLRDHUP;
    if (interest & M2_POLL_WRITE)
        m |= EPOLLOUT;
    return m;
}

static int backend_open(m2_poll *p)
{
    p->handle = epoll_create1(EPOLL_CLOEXEC);
    if (p->handle < 0)
        return -1;
    p->armed = (unsigned int *) calloc((size_t) p->nfiles, sizeof(unsigned int));
    p->raw = (struct epoll_event *) calloc((size_t) p->nfiles, sizeof(struct epoll_event));
    return (p->armed && p->raw) ? 0 : -1;
}

static void backend_close(m2_poll *p)
{
    if (p->handle >= 0)
        close(p->handle);
    free(p->armed);
    free(p->raw);
}

static void backend_update(m2_poll *p, int fd, int oldrw, int newrw, int oneshot)
{
    unsigned int want = wanted_mask(newrw);
    unsigned int have = p->armed[fd];
    struct epoll_event ev;

    (void) oldrw;
    (void) oneshot; /* one-shot write interest is dropped by m2_poll_wait, epoll's own flag would disarm reads too */
    if (want == have)
        return;
    memset(&ev, 0, sizeof(ev));
    ev.events = want;
    ev.data.fd = fd;
    if (want == 0) {
        epoll_ctl(p->handle, EPOLL_CTL_DEL, fd, NULL);
    } else if (have == 0) {
        if (epoll_ctl(p->handle, EPOLL_CTL_ADD, fd, &ev) < 0 && errno == EEXIST)
            epoll_ctl(p->handle, EPOLL_CTL_MOD, fd, &ev);
    } else if (epoll_ctl(p->handle, EPOLL_CTL_MOD, fd, &ev) < 0 && errno == ENOENT) {
        epoll_ctl(p->handle, EPOLL_CTL_ADD, fd, &ev);
    }
    p->armed[fd] = want;
}

static int backend_wait(m2_poll *p, long long timeout_us)
{
    int ms = timeout_us < 0 ? -1 : (int) ((timeout_us + 999) / 1000);
    int n, i;

    n = epoll_wait(p->handle, p->raw, p->nfiles, ms);
    if (n < 0)
        return -1;
    for (i = 0; i < n; ++i) {
        unsigned int ev = p->raw[i].events;
        int fd = p->raw[i].data.fd;
        int eof = (ev & (EPOLLERR | EPOLLHUP | EPOLLRDHUP)) != 0;

        if (fd < 0 || fd >= p->nfiles)
            continue;
        if ((p->interest[fd] & M2_POLL_READ) && (ev & (EPOLLIN | EPOLLRDHUP | EPOLLERR | EPOLLHUP)))
            push_event(p, fd, M2_POLL_READ, eof, 0);
        if ((p->interest[fd] & M2_POLL_WRITE) && (ev & (EPOLLOUT | EPOLLERR | EPOLLHUP)))
            push_event(p, fd, M2_POLL_WRITE, eof, send_space(fd));
    }
    return 0;
}

#endif

/* ---- common part ---- */

m2_poll *m2_poll_new(int nfiles)
{
    m2_poll *p;

    if (nfiles <= 0)
        return NULL;
    p = (m2_poll *) calloc(1, sizeof(*p));
    if (!p)
        return NULL;
    p->handle = -1;
    p->nfiles = nfiles;
    p->events = (poll_event *) calloc((size_t) nfiles * 2, sizeof(poll_event));
    p->write_index = (int *) malloc(sizeof(int) * (size_t) nfiles);
    p->client_data = (void **) calloc((size_t) nfiles, sizeof(void *));
    p->interest = (int *) calloc((size_t) nfiles, sizeof(int));
    if (!p->events || !p->write_index || !p->client_data || !p->interest || backend_open(p) < 0) {
        m2_poll_delete(p);
        return NULL;
    }
    memset(p->write_index, 0xff, sizeof(int) * (size_t) nfiles);
    return p;
}

void m2_poll_delete(m2_poll *p)
{
    if (!p)
        return;
    backend_close(p);
    free(p->events);
    free(p->write_index);
    free(p->client_data);
    free(p->interest);
    free(p);
}

void m2_poll_add(m2_poll *p, int fd, void *client_data, int rw, int oneshot)
{
    int old, bits;

    if (fd < 0 || fd >= p->nfiles) {
        report("descriptor %d out of range", fd);
        return;
    }
    if (p->interest[fd] & rw)
        return;
    old = p->interest[fd] & IDLE_INTEREST;
    bits = rw & IDLE_INTEREST;
    p->interest[fd] |= bits;
    if (oneshot)
        p->interest[fd] |= M2_POLL_WRITE_ONESHOT;
    else if (bits & M2_POLL_WRITE)
        p->interest[fd] &= ~M2_POLL_WRITE_ONESHOT;
    p->client_data[fd] = client_data;
    backend_update(p, fd, old, p->interest[fd] & IDLE_INTEREST, oneshot);
}

void m2_poll_forget(m2_poll *p, int fd)
{
    if (fd < 0 || fd >= p->nfiles)
        return;
#if defined(M2_POLL_EPOLL)
    /* The descriptor may already be closed (no error then) or still open through a dup: either way the
     * kernel registration and the armed state go, so a reused descriptor number registers afresh. */
    if (p->armed[fd]) {
        epoll_ctl(p->handle, EPOLL_CTL_DEL, fd, NULL);
        p->armed[fd] = 0;
    }
#elif defined(M2_POLL_WSAPOLL)
    backend_unlist(p, fd);
#endif
    p->client_data[fd] = NULL;
    p->interest[fd] = 0;
}

void m2_poll_remove(m2_poll *p, int fd)
{
    if (fd < 0 || fd >= p->nfiles)
        return;
    backend_update(p, fd, p->interest[fd] & IDLE_INTEREST, 0, 0);
    m2_poll_forget(p, fd);
}

int m2_poll_wait(m2_poll *p, long long timeout_us)
{
    int i;

    p->nevents = 0;
    memset(p->write_index, 0xff, sizeof(int) * (size_t) p->nfiles);
    if (backend_wait(p, timeout_us) < 0)
        return -1;
    /* a one-shot write interest ends with the event that reports it */
    for (i = 0; i < p->nevents; ++i) {
        int fd = p->events[i].ident;

        if (p->events[i].filter == M2_POLL_WRITE && (p->interest[fd] & M2_POLL_WRITE_ONESHOT)
            && (p->interest[fd] & M2_POLL_WRITE)) {
            int old = p->interest[fd] & IDLE_INTEREST;

            p->interest[fd] &= ~M2_POLL_WRITE;
            backend_update(p, fd, old, p->interest[fd] & IDLE_INTEREST, 0);
        }
    }
    return p->nevents;
}

int m2_poll_check(m2_poll *p, int fd, unsigned int idx)
{
    const poll_event *e;

    if (idx >= (unsigned int) p->nevents || fd < 0 || fd >= p->nfiles)
        return 0;
    e = &p->events[idx];
    if (e->ident != fd)
        return 0;
    if (e->eof)
        return M2_POLL_EOF;
    if (e->filter == M2_POLL_READ)
        return (p->interest[fd] & M2_POLL_READ) ? M2_POLL_READ : 0;
    /* interest is zero only after remove/forget: rejects events of a descriptor destroyed mid-iteration */
    return p->interest[fd] ? M2_POLL_WRITE : 0;
}

void m2_poll_clear_event(m2_poll *p, int fd, unsigned int idx)
{
    if (idx >= (unsigned int) p->nevents)
        return;
    if (p->events[idx].ident == fd)
        p->events[idx].ident = 0;
}

int m2_poll_event_fd(const m2_poll *p, unsigned int idx)
{
    return idx < (unsigned int) p->nevents ? p->events[idx].ident : 0;
}

void *m2_poll_event_data(const m2_poll *p, unsigned int idx)
{
    int fd;

    if (idx >= (unsigned int) p->nevents)
        return NULL;
    fd = p->events[idx].ident;
    return (fd < 0 || fd >= p->nfiles) ? NULL : p->client_data[fd];
}

int m2_poll_buffer_space(m2_poll *p, int fd)
{
    int idx;

    if (fd < 0 || fd >= p->nfiles)
        return 0;
    idx = p->write_index[fd];
    if (idx >= 0 && idx < p->nevents && p->events[idx].ident == fd)
        return p->events[idx].data;
    /* Callers flush while handling a read event, when no write event exists. */
    return send_space(fd);
}

#else /* no backend for this platform: every call fails or does nothing */

m2_poll *m2_poll_new(int nfiles) { (void) nfiles; return NULL; }
void m2_poll_delete(m2_poll *p) { (void) p; }
void m2_poll_set_error_hook(void (*hook)(const char *message)) { (void) hook; }
void m2_poll_add(m2_poll *p, int fd, void *d, int rw, int o) { (void) p; (void) fd; (void) d; (void) rw; (void) o; }
void m2_poll_remove(m2_poll *p, int fd) { (void) p; (void) fd; }
void m2_poll_forget(m2_poll *p, int fd) { (void) p; (void) fd; }
int m2_poll_wait(m2_poll *p, long long t) { (void) p; (void) t; errno = ENOSYS; return -1; }
int m2_poll_check(m2_poll *p, int fd, unsigned int idx) { (void) p; (void) fd; (void) idx; return 0; }
void m2_poll_clear_event(m2_poll *p, int fd, unsigned int idx) { (void) p; (void) fd; (void) idx; }
int m2_poll_event_fd(const m2_poll *p, unsigned int idx) { (void) p; (void) idx; return 0; }
void *m2_poll_event_data(const m2_poll *p, unsigned int idx) { (void) p; (void) idx; return NULL; }
int m2_poll_buffer_space(m2_poll *p, int fd) { (void) p; (void) fd; return 0; }

#endif
