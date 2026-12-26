/* SPDX-License-Identifier: MIT */
/* Threads in known waits, for the test of threads.c. Prints "ready" when they are all there. */
#include <pthread.h>
#include <pthread_np.h>
#include <stdio.h>
#include <unistd.h>

static int ends[2];
static pthread_mutex_t held = PTHREAD_MUTEX_INITIALIZER;

static void *sleeps(void *arg) { (void)arg; sleep(600); return NULL; }
static void *reads(void *arg) { char c; (void)arg; return read(ends[0], &c, 1) == 1 ? &ends : NULL; }
static void *locks(void *arg) { (void)arg; pthread_mutex_lock(&held); return NULL; }
static void *spins(void *arg) { volatile unsigned long n = 0; (void)arg; for (;;) n++; return NULL; }
static void *forks(void *arg) /* the parent waits inside the kernel until the child goes */
{
    (void)arg;
    if (vfork() == 0) {
        sleep(600);
        _exit(0);
    }
    return NULL;
}

int main(void)
{
    static const struct { const char *name; void *(*run)(void *); } all[] = {
        {"w-sleep", sleeps}, {"w-read-1", reads}, {"w-read-2", reads}, {"w-mutex", locks}, {"w-spin", spins}, {"w-fork", forks},
    };
    pthread_t thread;

    if (pipe(ends))
        return 1;
    pthread_mutex_lock(&held);
    for (unsigned i = 0; i < sizeof(all) / sizeof(*all); i++) {
        if (pthread_create(&thread, NULL, all[i].run, NULL))
            return 1;
        pthread_set_name_np(thread, all[i].name);
    }
    sleep(3);
    puts("ready");
    fflush(stdout);
    sleep(600);
    return 0;
}
