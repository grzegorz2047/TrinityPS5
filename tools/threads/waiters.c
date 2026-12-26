/* SPDX-License-Identifier: MIT */
/* Threads and processes in known waits, for the test of threads.c. Prints "ready <pid>" when they are all there. */
#include <fcntl.h>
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

/* Another process that reads the same pipe, or waits for a lock on a file this one holds. */
static void other(const char *name, int file)
{
    struct flock whole = {.l_type = F_WRLCK};
    char c;

    if (fork())
        return;
    pthread_set_name_np(pthread_self(), name);
    if (file < 0)
        _exit(read(ends[0], &c, 1) == 1);
    _exit(fcntl(file, F_SETLKW, &whole));
}

int main(int argc, char **argv)
{
    struct flock whole = {.l_type = F_WRLCK};
    static const struct { const char *name; void *(*run)(void *); } all[] = {
        {"w-sleep", sleeps}, {"w-read-1", reads}, {"w-read-2", reads},
        {"w-mutex", locks},  {"w-spin", spins},   {"w-fork", forks},
    };
    pthread_t thread;

    const int file = argc > 1 ? open(argv[1], O_RDWR | O_CREAT, 0600) : -1;
    if (file < 0 || fcntl(file, F_SETLK, &whole) || pipe(ends))
        return 1;
    other("o-read", -1);
    other("o-lockf", file);
    pthread_mutex_lock(&held);
    for (unsigned i = 0; i < sizeof(all) / sizeof(*all); i++) {
        if (pthread_create(&thread, NULL, all[i].run, NULL))
            return 1;
        pthread_set_name_np(thread, all[i].name);
    }
    sleep(3);
    printf("ready %d\n", (int)getpid());
    fflush(stdout);
    sleep(600);
    return 0;
}
