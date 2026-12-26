/* SPDX-License-Identifier: MIT */
/*
 * What each thread of a process waits for, for a process that hangs. Reads only: it asks the kernel for its list of
 * processes and threads (sysctl kern.proc) and prints. It sends no signal, attaches to nothing, opens no file and
 * writes to no other process.
 *
 * It asks for nothing that needs a lock of the process that hangs: open files (KERN_PROC_FILEDESC) and mappings
 * (KERN_PROC_VMMAP) would wait behind the very lock this is to name.
 *
 * Usage: threads [start of the process's name]. A payload gets no arguments; then it looks for DEFAULT_NAME.
 * The same source builds for the console with the payload SDK and for FreeBSD, where the test runs.
 */
#include <sys/param.h>
#include <sys/proc.h>
#include <sys/sysctl.h>
#include <sys/user.h>

#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef DEFAULT_NAME
#define DEFAULT_NAME "pw_runner"
#endif
#ifndef TDF_SINTR
#define TDF_SINTR 0x00000008 /* the sleep can be interrupted; hidden from programs on newer FreeBSD */
#endif
#ifndef P_SYSTEM
#define P_SYSTEM 0x00200
#endif

_Static_assert(sizeof(struct kinfo_proc) == 1088, "not the layout this was written for");

enum { SAMPLES = 3, PAUSE_US = 700 * 1000 };

struct list {
    struct kinfo_proc *at;
    size_t count;
};

/* Every stage is printed before it starts: if the kernel does not come back, the last line says from where. */
static int ask(const char *what, int kind, int pid, struct list *out)
{
    int mib[4] = {CTL_KERN, KERN_PROC, kind, pid};
    const u_int words = pid ? 4 : 3;

    out->at = NULL;
    out->count = 0;
    printf("asking for %s\n", what);
    for (int attempt = 0; attempt < 5; attempt++) {
        size_t size = 0;
        if (sysctl(mib, words, NULL, &size, NULL, 0))
            break;
        size += size / 4 + 16 * sizeof(struct kinfo_proc); /* threads may start in between */
        struct kinfo_proc *buffer = malloc(size);
        if (!buffer)
            break;
        if (!sysctl(mib, words, buffer, &size, NULL, 0)) {
            if (size && (size % sizeof(*buffer) || buffer->ki_structsize != (int)sizeof(*buffer))) {
                printf("  the kernel's records are %d bytes, %zu in all; expected %zu each\n", buffer->ki_structsize,
                       size, sizeof(*buffer));
                free(buffer);
                return -1;
            }
            out->at = buffer;
            out->count = size / sizeof(*buffer);
            return 0;
        }
        const int error = errno;
        free(buffer);
        errno = error;
        if (error != ENOMEM)
            break;
    }
    printf("  failed: %s (%d)\n", strerror(errno), errno);
    return -1;
}

static const char *state(const struct kinfo_proc *k)
{
    static const char *const names[] = {"?", "start", "run", "sleep", "stop", "zombie", "idle", "lock"};
    const unsigned s = (unsigned char)k->ki_stat;
    return s < sizeof(names) / sizeof(*names) ? names[s] : "?";
}

/* A sleep no signal ends is a wait inside the kernel: a file's lock, the address space, a device. */
static int stuck_kind(const struct kinfo_proc *k)
{
    return k->ki_stat == SLOCK || (k->ki_stat == SSLEEP && !(k->ki_tdflags & TDF_SINTR));
}

static long switches(const struct kinfo_proc *k)
{
    return k->ki_rusage.ru_nvcsw + k->ki_rusage.ru_nivcsw;
}

static const struct kinfo_proc *find(const struct list *l, const struct kinfo_proc *like)
{
    for (size_t i = 0; i < l->count; i++)
        if (l->at[i].ki_tid == like->ki_tid && l->at[i].ki_pid == like->ki_pid)
            return &l->at[i];
    return NULL;
}

static void print_thread(const struct kinfo_proc *k, const struct list *before)
{
    const struct kinfo_proc *was = before ? find(before, k) : NULL;

    printf("tid=%d state=%s%s wait=%.*s lock=%.*s for=%us cpu=%d", (int)k->ki_tid, state(k),
           stuck_kind(k) ? "(kernel)" : "", WMESGLEN, k->ki_wmesg[0] ? k->ki_wmesg : "-", LOCKNAMELEN,
           k->ki_lockname[0] ? k->ki_lockname : "-", k->ki_slptime, k->ki_lastcpu);
    if (was)
        printf(" ran=%lluus switched=%ld", (unsigned long long)(k->ki_runtime - was->ki_runtime),
               switches(k) - switches(was));
    else
        printf(" ran=? switched=?");
    printf(" channel=%p thread=%p name=%.*s%.*s\n", k->ki_wchan, (void *)k->ki_tdaddr, TDNAMLEN, k->ki_tdname,
           (int)sizeof(k->ki_moretdname) - 1, k->ki_moretdname);
}

static int same_channel(const struct list *l, int pid, const void *channel)
{
    for (size_t i = 0; channel && i < l->count; i++)
        if (l->at[i].ki_pid == pid && l->at[i].ki_wchan == channel)
            return 1;
    return 0;
}

static void print_process(int pid)
{
    struct list samples[SAMPLES] = {0};
    int good = 0;

    for (int i = 0; i < SAMPLES; i++) {
        if (i)
            usleep(PAUSE_US);
        if (!ask("the threads of the process", KERN_PROC_PID | KERN_PROC_INC_THREAD, pid, &samples[good]))
            good++;
    }
    if (good) {
        const struct list *last = &samples[good - 1];
        printf("-- pid=%d: %zu threads, ran= and switched= over %d samples\n", pid, last->count, good);
        for (size_t i = 0; i < last->count; i++)
            print_thread(&last->at[i], good > 1 ? &samples[0] : NULL);
    }
    for (int i = 0; i < good; i++)
        free(samples[i].at);
}

/* The holder of a lock may be in another process, such as the one that serves files. */
static void print_others(int pid)
{
    struct list all;

    if (ask("the threads of all processes", KERN_PROC_ALL | KERN_PROC_INC_THREAD, 0, &all))
        return;
    printf("-- other processes: threads on a channel of pid=%d, or in a wait inside the kernel (%zu threads seen)\n",
           pid, all.count);
    for (size_t i = 0; i < all.count; i++) {
        const struct kinfo_proc *k = &all.at[i];
        const int same = same_channel(&all, pid, k->ki_wchan);
        if (k->ki_pid == pid || k->ki_pid == getpid() || (!same && (k->ki_flag & P_SYSTEM || !stuck_kind(k))))
            continue;
        printf("%s pid=%d comm=%.*s ", same ? "SAME CHANNEL" : "kernel wait", k->ki_pid, COMMLEN, k->ki_comm);
        print_thread(k, NULL);
    }
    free(all.at);
}

int main(int argc, char **argv)
{
    const char *name = argc > 1 && argv[1][0] ? argv[1] : DEFAULT_NAME;
    struct list processes;
    int found = 0;

    setvbuf(stdout, NULL, _IOLBF, 0);
    printf("threads: reads only, looks for %s\n", name);
    if (ask("the processes", KERN_PROC_PROC, 0, &processes))
        return 1;
    for (size_t i = 0; i < processes.count; i++) {
        const struct kinfo_proc *k = &processes.at[i];
        if (k->ki_pid == getpid() || strncmp(k->ki_comm, name, strlen(name)))
            continue;
        found++;
        printf("== pid=%d comm=%.*s threads=%d state=%s\n", k->ki_pid, COMMLEN, k->ki_comm, k->ki_numthreads, state(k));
        print_process(k->ki_pid);
        print_others(k->ki_pid);
    }
    if (!found) /* still shows whether the kernel answers and in what layout */
        printf("no such process among %zu\n", processes.count);
    free(processes.at);
    printf("threads: done\n");
    return found ? 0 : 2;
}
