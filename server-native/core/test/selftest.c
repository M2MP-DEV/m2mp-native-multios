/* SPDX-License-Identifier: MIT */
#include "m2native/compat.h"
#include "m2native/md5.h"
#include "m2native/poll.h"
#include "m2native/signal.h"
#include "m2native/sync.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
            failures++;                                                          \
        }                                                                        \
    } while (0)

static void test_md5(void)
{
    static const struct { const char *in; const char *hex; } v[] = {
        {"", "d41d8cd98f00b204e9800998ecf8427e"},
        {"a", "0cc175b9c0f1b6a831c399e269772661"},
        {"abc", "900150983cd24fb0d6963f7d28e17f72"},
        {"message digest", "f96b697d7cb7938d525a2f31aaf161d0"},
        {"abcdefghijklmnopqrstuvwxyz", "c3fcd3d76192e4007dfb496cca67e13b"},
        {"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789", "d174ab98d277d9f5a5611c2c9f419d9f"},
        {"12345678901234567890123456789012345678901234567890123456789012345678901234567890",
         "57edf4a22be3c955ac49da2e2107b67a"},
    };
    char out[33];
    size_t i;
    m2_md5_ctx c;
    unsigned char d[16];

    for (i = 0; i < sizeof(v) / sizeof(v[0]); ++i) {
        m2_md5_hex(v[i].in, strlen(v[i].in), out);
        CHECK(strcmp(out, v[i].hex) == 0);
    }
    /* incremental input across block boundaries */
    m2_md5_init(&c);
    for (i = 0; i < 8; ++i)
        m2_md5_update(&c, "1234567890", 10);
    m2_md5_final(d, &c);
    m2_md5_hex("12345678901234567890123456789012345678901234567890123456789012345678901234567890", 80, out);
    {
        char split[33];
        static const char digits[] = "0123456789abcdef";
        for (i = 0; i < 16; ++i) {
            split[i * 2] = digits[d[i] >> 4];
            split[i * 2 + 1] = digits[d[i] & 15];
        }
        split[32] = '\0';
        CHECK(strcmp(split, out) == 0);
    }
}

static void test_compat(void)
{
    char buf[8];

    CHECK(m2_strlcpy(buf, "abcdefghij", sizeof(buf)) == 10);
    CHECK(strcmp(buf, "abcdefg") == 0);
    CHECK(m2_strlcat(buf, "xyz", sizeof(buf)) == 10);
    CHECK(strcmp(buf, "abcdefg") == 0);
    m2_strlcpy(buf, "ab", sizeof(buf));
    CHECK(m2_strlcat(buf, "cd", sizeof(buf)) == 4);
    CHECK(strcmp(buf, "abcd") == 0);
}

#if !defined(M2_OS_WINDOWS)

#include <pthread.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

static void test_poll(void)
{
    int sv[2];
    int n;
    int ev = 0;
    char c = 'x';
    m2_poll *p = m2_poll_new(256);
    int marker = 7;
    int i;

    CHECK(p != NULL);
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);

    m2_poll_add(p, sv[0], &marker, M2_POLL_READ, 0);
    CHECK(m2_poll_wait(p, 0) == 0);
    CHECK(write(sv[1], &c, 1) == 1);
    n = m2_poll_wait(p, 1000000);
    CHECK(n == 1);
    CHECK(m2_poll_event_fd(p, 0) == sv[0]);
    CHECK(m2_poll_event_data(p, 0) == &marker);
    CHECK(m2_poll_check(p, sv[0], 0) == M2_POLL_READ);
    CHECK(m2_poll_check(p, sv[1], 0) == 0);
    m2_poll_clear_event(p, sv[0], 0);
    CHECK(m2_poll_check(p, sv[0], 0) == 0);
    CHECK(m2_poll_buffer_space(p, sv[0]) > 0); /* no write event this round: asked from the kernel */
    CHECK(read(sv[0], &c, 1) == 1);

    /* one-shot write interest reports once */
    m2_poll_add(p, sv[0], &marker, M2_POLL_WRITE, 1);
    n = m2_poll_wait(p, 1000000);
    for (i = 0; i < n; ++i)
        if (m2_poll_check(p, sv[0], (unsigned) i) == M2_POLL_WRITE) {
            ev = 1;
            CHECK(m2_poll_buffer_space(p, sv[0]) > 0);
        }
    CHECK(ev == 1);
    n = m2_poll_wait(p, 0);
    for (i = 0; i < n; ++i)
        CHECK(m2_poll_check(p, sv[0], (unsigned) i) != M2_POLL_WRITE);

    /* peer close reports end of file */
    close(sv[1]);
    n = m2_poll_wait(p, 1000000);
    ev = 0;
    for (i = 0; i < n; ++i)
        if (m2_poll_check(p, sv[0], (unsigned) i) == M2_POLL_EOF)
            ev = 1;
    CHECK(ev == 1);

    m2_poll_remove(p, sv[0]);
    CHECK(m2_poll_wait(p, 0) == 0);
    close(sv[0]);
    m2_poll_delete(p);
}

#if defined(M2NATIVE_TEST_ALIASES)
#include <sys/time.h>

extern void *fdwatch_new(int);
extern void fdwatch_delete(void *);
extern void fdwatch_add_fd(void *, int, void *, int, int);
extern int fdwatch(void *, struct timeval *);
extern int fdwatch_check_event(void *, int, unsigned int);
extern char *lutil_md5_data(const unsigned char *, unsigned int, char *);

static void test_aliases(void)
{
    int sv[2];
    char c = 1;
    char hex[33];
    struct timeval tv = {1, 0};
    void *w = fdwatch_new(64);

    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    fdwatch_add_fd(w, sv[0], NULL, M2_POLL_READ, 0);
    CHECK(write(sv[1], &c, 1) == 1);
    CHECK(fdwatch(w, &tv) == 1);
    CHECK(fdwatch_check_event(w, sv[0], 0) == M2_POLL_READ);
    fdwatch_delete(w);
    close(sv[0]);
    close(sv[1]);
    CHECK(strcmp(lutil_md5_data((const unsigned char *) "abc", 3, hex), "900150983cd24fb0d6963f7d28e17f72") == 0);
}
#endif

static m2_sem sem_work, sem_done;
static volatile int produced;

static void *consumer(void *arg)
{
    int i;

    (void) arg;
    for (i = 0; i < 100; ++i) {
        m2_sem_wait(&sem_work);
        __sync_fetch_and_add(&produced, 1);
        m2_sem_post(&sem_done, 1);
    }
    return NULL;
}

static void test_sem(void)
{
    pthread_t t;
    int i;

    CHECK(m2_sem_init(&sem_work, 0) == 0);
    CHECK(m2_sem_init(&sem_done, 0) == 0);
    CHECK(m2_sem_trywait(&sem_work) == 1);
    pthread_create(&t, NULL, consumer, NULL);
    for (i = 0; i < 100; ++i)
        m2_sem_post(&sem_work, 1);
    for (i = 0; i < 100; ++i)
        CHECK(m2_sem_wait(&sem_done) == 0);
    pthread_join(t, NULL);
    CHECK(produced == 100);
    m2_sem_close(&sem_work);
    CHECK(m2_sem_wait(&sem_work) == 1);
    m2_sem_destroy(&sem_work);
    m2_sem_destroy(&sem_done);
}

static volatile int shutdown_flag;
static volatile int user1_seen;
static void on_user1(void) { user1_seen = 1; }

static const char *crash_file = "m2native_selftest_crash.txt";

static void test_signal(void)
{
    m2_signal_config cfg;
    pid_t pid;
    int status = 0;
    FILE *f;
    char line[256] = "";

    memset(&cfg, 0, sizeof(cfg));
    cfg.shutdown_flag = &shutdown_flag;
    cfg.on_user1 = on_user1;
    cfg.crash_file = crash_file;
    CHECK(m2_signal_install(&cfg) == 0);
    raise(SIGUSR1);
    CHECK(user1_seen == 1);
    raise(SIGTERM);
    CHECK(shutdown_flag == 1);
    m2_signal_timer_enable(5);
    m2_signal_timer_disable();

    /* a crashing child leaves a report and still dies of the signal */
    remove(crash_file);
    signal(SIGCHLD, SIG_DFL); /* the installed handler would reap the child before waitpid */
    pid = fork();
    if (pid == 0) {
        raise(SIGABRT);
        _exit(0);
    }
    CHECK(pid > 0);
    CHECK(waitpid(pid, &status, 0) == pid);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
    f = fopen(crash_file, "r");
    CHECK(f != NULL);
    if (f) {
        CHECK(fgets(line, sizeof(line), f) != NULL);
        CHECK(strstr(line, "fatal signal") != NULL);
        fclose(f);
    }
    remove(crash_file);
}

#endif

int main(void)
{
    CHECK(M2NATIVE_API_VERSION >= 1);
    test_md5();
    test_compat();
#if !defined(M2_OS_WINDOWS)
    test_poll();
#if defined(M2NATIVE_TEST_ALIASES)
    test_aliases();
#endif
    test_sem();
    test_signal();
#endif
    if (failures) {
        fprintf(stderr, "m2native_selftest: %d failure(s)\n", failures);
        return 1;
    }
    printf("m2native_selftest ok (api %d)\n", M2NATIVE_API_VERSION);
    return 0;
}
