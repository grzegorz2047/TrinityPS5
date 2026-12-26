/* SPDX-License-Identifier: MIT */
/*
 * What each thread of a process waits for, for a process that hangs. This source only asks the kernel for its list of
 * processes and threads (sysctl kern.proc) and prints. It sends no signal, attaches to nothing, opens no file and
 * changes nothing in another process.
 *
 * The payload around it does a little more: before main, the SDK's startup code changes the program's OWN rights
 * and its own range for system calls through kernel memory, and looks up the libraries it needs. That is so in every
 * payload built with this SDK. If not even the first line appears, the start itself may wait for a file's lock.
 *
 * It asks for nothing that needs a lock of the process that hangs: open files (KERN_PROC_FILEDESC), mappings
 * (KERN_PROC_VMMAP) and kernel stacks (KERN_PROC_KSTACK) could wait behind the very lock this is to name.
 *
 * How to read a line (FreeBSD 11; the console's kernel may differ):
 *   state=lock        waits for a mutex or rwlock of the kernel, named in lock=; there is no channel
 *   state=sleep       wait= is the reason. For sx and lockmgr locks, such as a file's, it is the lock's name or the
 *                     caller's text, and channel= is the lock. The names are cut to 8 characters.
 *   (no-signal)       no signal ends this wait: so mostly a wait inside the kernel. A wait without the mark can be
 *                     one too, such as lockf.
 *   for=              since the thread last went to sleep; a wait that is repeated starts anew
 *   on=               the CPU it is on now. state=run on=3 ran=0us switched=0: has not left that CPU in between.
 *   flags= with OWNER the thread holds a mutex or rwlock a more urgent one waits for. For the other kinds of lock no
 *                     field names the holder; look for threads in another wait, or running.
 *
 * The console's records are 8 bytes longer than FreeBSD's. Where the later fields are then is not assumed but found,
 * see learn(); a field that cannot be placed is printed as ?. It also does not know every question FreeBSD knows, so
 * which one gives the threads is found out as well, see choose().
 *
 * Usage: threads [start of the process's name]. A payload gets no arguments; then it looks for DEFAULT_NAME.
 * The same source builds for the console with the payload SDK and for FreeBSD, where the test runs.
 */
#include <sys/param.h>
#include <sys/proc.h>
#include <sys/sysctl.h>
#include <sys/user.h>

#include <errno.h>
#include <pthread.h>
#include <pthread_np.h>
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
#ifndef TDF_BORROWING
#define TDF_BORROWING 0x00000001 /* runs with the priority of one that waits for it */
#endif
#ifndef P_SYSTEM
#define P_SYSTEM 0x00200
#endif

_Static_assert(sizeof(struct kinfo_proc) == 1088, "not the layout this was written for");

enum { SAMPLES = 2, PAUSE_US = 1500 * 1000 };

struct list {
    struct kinfo_proc *at;
    size_t count;
};

struct raw {
    char *at;
    size_t count;
    size_t size; /* of one record */
};

/* How far the fields have moved that lie behind ki_comm, the last one whose place is known; UNKNOWN: not found. */
enum { UNKNOWN = -1, MOST_EXTRA = 64 };
static struct {
    int cpu, tid, switches, thread, flags;
} moved = {UNKNOWN, UNKNOWN, UNKNOWN, UNKNOWN, UNKNOWN};

/* Which question gives the threads of one process, and of all. */
static int one_kind = UNKNOWN, all_kind = UNKNOWN;

/* A question to the kernel. TEST_KNOWS, for the test: the only kinds that a kernel knows, as a set of bits. */
static int question(int kind, int argument, void *buffer, size_t *size)
{
    int mib[4] = {CTL_KERN, KERN_PROC, kind, argument};
#ifdef TEST_KNOWS
    if (!((TEST_KNOWS) >> kind & 1)) {
        errno = ENOENT;
        return -1;
    }
#endif
    return sysctl(mib, kind == KERN_PROC_ALL || (kind & ~KERN_PROC_INC_THREAD) == KERN_PROC_PROC ? 3 : 4, buffer, size,
                  NULL, 0);
}

#ifdef TEST_GAP_AT
/* For the test: records as another kernel might give them, with 8 bytes more at a place. */
static void widen(struct raw *raw)
{
    const size_t wide = raw->size + 8, rest = raw->size - TEST_GAP_AT;
    char *out = calloc(raw->count ? raw->count : 1, wide);

    if (!out)
        abort();
    for (size_t i = 0; i < raw->count; i++) {
        memcpy(out + i * wide, raw->at + i * raw->size, TEST_GAP_AT);
        memcpy(out + i * wide + TEST_GAP_AT + 8, raw->at + i * raw->size + TEST_GAP_AT, rest);
        *(int *)(void *)(out + i * wide) = (int)wide;
    }
    free(raw->at);
    raw->at = out;
    raw->size = wide;
}
#endif

/* Every stage is printed before it starts: if the kernel does not come back, the last line says from where. */
static int ask_raw(const char *what, int kind, int pid, struct raw *out)
{
    out->at = NULL;
    out->count = out->size = 0;
    printf("asking for %s (kind %d)\n", what, kind);
    for (int attempt = 0; attempt < 5; attempt++) {
        size_t size = 0;
        if (question(kind, pid, NULL, &size))
            break;
        size += size / 4 + 16 * sizeof(struct kinfo_proc); /* threads may start in between */
        printf("  fetching up to %zu bytes\n", size); /* takes one lock more than the question for the size */
        char *buffer = malloc(size);
        if (!buffer)
            break;
        if (!question(kind, pid, buffer, &size)) {
            int record = (int)sizeof(struct kinfo_proc);
            if (size)
                memcpy(&record, buffer, sizeof(record));
            if (record < (int)sizeof(struct kinfo_proc) || record > (int)sizeof(struct kinfo_proc) + MOST_EXTRA ||
                record % 8 || size % (size_t)record) {
                printf("  the kernel's records are %d bytes, %zu in all; expected %zu each\n", record, size,
                       sizeof(struct kinfo_proc));
                free(buffer);
                return -1;
            }
            out->at = buffer;
            out->size = (size_t)record;
            out->count = size / out->size;
#ifdef TEST_GAP_AT
            widen(out);
#endif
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

/* The threads of one process. If the kernel has no question for that, they are picked from those of all processes. */
static int ask_threads(const char *what, int pid, struct raw *out)
{
    size_t kept = 0;

    if (one_kind != UNKNOWN)
        return ask_raw(what, one_kind, pid, out);
    if (ask_raw(what, all_kind, 0, out))
        return -1;
    for (size_t i = 0; i < out->count; i++) {
        const char *from = out->at + i * out->size;
        int owner;
        memcpy(&owner, from + offsetof(struct kinfo_proc, ki_pid), sizeof(owner));
        if (owner == pid)
            memmove(out->at + kept++ * out->size, from, out->size);
    }
    out->count = kept;
    return 0;
}

/* The records in FreeBSD's layout. What has no known place stays 0. */
static int convert(struct raw raw, struct list *out)
{
    const size_t known = offsetof(struct kinfo_proc, ki_emul);

    out->at = calloc(raw.count ? raw.count : 1, sizeof(*out->at));
    out->count = 0;
    if (!out->at) {
        free(raw.at);
        return -1;
    }
    out->count = raw.count;
    for (size_t i = 0; i < raw.count; i++) {
        const char *from = raw.at + i * raw.size;
        struct kinfo_proc *k = &out->at[i];
        memcpy(k, from, known);
#define TAKE(field, by)                                                                                               \
    do {                                                                                                              \
        if ((by) != UNKNOWN)                                                                                          \
            memcpy(&k->field, from + offsetof(struct kinfo_proc, field) + (by), sizeof(k->field));                    \
    } while (0)
        TAKE(ki_oncpu, moved.cpu);
        TAKE(ki_lastcpu, moved.cpu);
        TAKE(ki_moretdname, moved.cpu == 0 ? 0 : UNKNOWN);
        TAKE(ki_numthreads, moved.tid);
        TAKE(ki_tid, moved.tid);
        TAKE(ki_rusage.ru_nvcsw, moved.switches);
        TAKE(ki_rusage.ru_nivcsw, moved.switches);
        TAKE(ki_tdaddr, moved.thread);
        TAKE(ki_tdflags, moved.flags);
#undef TAKE
    }
    free(raw.at);
    return 0;
}

static long word(const struct raw *raw, size_t record, size_t at)
{
    long value;
    memcpy(&value, raw->at + record * raw->size + at, sizeof(value));
    return value;
}

static int number(const struct raw *raw, size_t record, size_t at)
{
    int value;
    memcpy(&value, raw->at + record * raw->size + at, sizeof(value));
    return value;
}

/* Keeps a place if it is the only one that fits. */
static void fits(int *found, int *times, int by)
{
    *found = ++*times == 1 ? by : UNKNOWN;
}

/* A thread that does what is known: it has a name, and it sleeps. */
static const char helper_name[] = "threads-helper";
static volatile int helper_tid;

static void *helper(void *unused)
{
    (void)unused;
    helper_tid = pthread_getthreadid_np();
    for (;;)
        sleep(1000);
    return NULL;
}

/* Where in this program's own records a known value stands, for a layout that is not the expected one. */
static void print_places(const struct raw *own, const char *what, const void *value, size_t bytes)
{
    printf("  %s is at", what);
    for (size_t record = 0; record < own->count; record++) {
        printf(" [record %zu:", record);
        for (size_t at = 0; at + bytes <= own->size; at += bytes == sizeof(int) ? sizeof(int) : 1)
            if (!memcmp(own->at + record * own->size + at, value, bytes))
                printf(" %zu", at);
        printf("]");
    }
    printf("\n");
}

/* The fields up to ki_comm must be where FreeBSD has them: proved on this program's own two threads. */
static int prove(const struct raw *own, size_t helper_record)
{
    const int pid = getpid(), parent = getppid(), tid = helper_tid;
    int wrong = 0;

    for (size_t i = 0; i < own->count; i++) {
        struct kinfo_proc k;
        memcpy(&k, own->at + i * own->size, offsetof(struct kinfo_proc, ki_emul));
        if (k.ki_pid != pid || k.ki_ppid != parent) {
            printf("  own process number and parent: %d and %d, not as expected\n", k.ki_pid, k.ki_ppid);
            wrong++;
        }
        if (i != helper_record)
            continue;
        printf("  helper: state=%d wait=\"%.*s\" for=%us name=%.*s\n", k.ki_stat, WMESGLEN, k.ki_wmesg, k.ki_slptime,
               TDNAMLEN, k.ki_tdname);
        if (k.ki_stat != SSLEEP || !k.ki_wchan || k.ki_wmesg[0] <= ' ' || k.ki_wmesg[0] > '~' || k.ki_lockname[0] ||
            k.ki_slptime < 1 || k.ki_slptime > 60 || strncmp(k.ki_tdname, helper_name, TDNAMLEN)) {
            printf("  a thread that sleeps does not look like one\n");
            wrong++;
        }
    }
    if (helper_record >= own->count) {
        printf("  the numbers of the own threads have no known place\n");
        wrong++;
    }
    if (!wrong)
        return 0;
    printf("  records of %zu bytes; nothing else is read, for the layout is not known\n", own->size);
    print_places(own, "the process number", &pid, sizeof(pid));
    print_places(own, "the parent's number", &parent, sizeof(parent));
    print_places(own, "the helper's number", &tid, sizeof(tid));
    print_places(own, "the helper's name", helper_name, sizeof(helper_name) - 1);
    return -1;
}

/*
 * Finds the questions this kernel knows: the threads of one process are right if this program's own are among them,
 * and it has at least two. Every kind is asked for the size only, then for the records. If none gives the threads, it
 * says what the kernel answered to each.
 */
static int choose(void)
{
    static const int all[] = {KERN_PROC_ALL, KERN_PROC_PROC | KERN_PROC_INC_THREAD};
    static const int tell[] = {KERN_PROC_ALL, KERN_PROC_PID, KERN_PROC_UID, KERN_PROC_RUID, KERN_PROC_PROC,
                               KERN_PROC_RGID, KERN_PROC_GID, KERN_PROC_PID | KERN_PROC_INC_THREAD,
                               KERN_PROC_UID | KERN_PROC_INC_THREAD, KERN_PROC_RUID | KERN_PROC_INC_THREAD,
                               KERN_PROC_PROC | KERN_PROC_INC_THREAD, KERN_PROC_RGID | KERN_PROC_INC_THREAD,
                               KERN_PROC_GID | KERN_PROC_INC_THREAD};
    struct raw own;
    size_t seen[2] = {0, 0}, size = 0;

    for (size_t i = 0; i < sizeof(all) / sizeof(*all) && all_kind == UNKNOWN; i++) {
        if (question(all[i], 0, NULL, &size))
            continue;
        all_kind = all[i];
        if (ask_threads("all threads, to pick this program's own", getpid(), &own)) {
            all_kind = UNKNOWN;
            continue;
        }
        seen[i] = own.count;
        if (own.count < 2)
            all_kind = UNKNOWN; /* one record for each process, not for each thread */
        free(own.at);
    }
    if (!question(KERN_PROC_PID | KERN_PROC_INC_THREAD, getpid(), NULL, &size))
        one_kind = KERN_PROC_PID | KERN_PROC_INC_THREAD;
    printf("  threads of one process: kind %d; of all: kind %d (-1: none; without the first they are picked)\n", one_kind,
           all_kind);
    if (one_kind != UNKNOWN || all_kind != UNKNOWN)
        return 0;
    printf("  no question gives the threads; own records seen: %zu and %zu\n", seen[0], seen[1]);
    for (size_t i = 0; i < sizeof(tell) / sizeof(*tell); i++) {
        const int by = tell[i] & ~KERN_PROC_INC_THREAD;
        const int argument = by == KERN_PROC_PID ? getpid() : by == KERN_PROC_UID || by == KERN_PROC_RUID ? (int)getuid()
                                                                                                         : (int)getgid();
        size = 0;
        errno = 0;
        const int answer = question(tell[i], argument, NULL, &size);
        printf("  kind %d: %s, %zu bytes\n", tell[i], answer ? strerror(errno) : "known", size);
    }
    return -1;
}

/* The record in which a thread's number stands, if the numbers have moved by so much. */
static size_t record_of(const struct raw *own, int tid, int by)
{
    for (size_t i = 0; i < own->count; i++)
        if (number(own, i, offsetof(struct kinfo_proc, ki_tid) + by) == tid)
            return i;
    return own->count;
}

/*
 * Finds the later fields, by what is known of them, and proves the earlier ones: this program knows the numbers of two
 * of its threads and how many the kernel lists; it switches at least as often as it sleeps; the address of a thread is
 * in the kernel and no two are the same; the flag "in memory" (4) is set for all threads. Needs no earlier test: it
 * runs every time.
 */
static int learn(void)
{
    enum { SLEEPS = 1100, IN_MEMORY = 4 }; /* of 1 ms, so that the helper has slept for a second */
    const size_t threads = offsetof(struct kinfo_proc, ki_numthreads);
    const size_t switched = offsetof(struct kinfo_proc, ki_rusage.ru_nvcsw);
    const size_t thread = offsetof(struct kinfo_proc, ki_tdaddr), flags = offsetof(struct kinfo_proc, ki_tdflags);
    const int own_tid = pthread_getthreadid_np();
    struct raw before, after, all = {0};
    pthread_t made;
    int n = 0;

    if (pthread_create(&made, NULL, helper, NULL)) {
        printf("the helper thread did not start\n");
        return -1;
    }
    pthread_set_name_np(made, helper_name);
    for (int i = 0; i < 1000 && !helper_tid; i++)
        usleep(1000);
    if (choose() || ask_threads("this program's own threads", getpid(), &before))
        return -1;
    for (int i = 0; i < SLEEPS; i++)
        usleep(1000);
    if (ask_threads("them again", getpid(), &after)) {
        free(before.at);
        return -1;
    }
    const int extra = (int)(after.size - sizeof(struct kinfo_proc));
    size_t own = after.count, was = before.count, other = after.count;
    if (before.size == after.size)
        for (int by = 0; by <= extra; by += 4) {
            const size_t i = record_of(&after, own_tid, by), j = record_of(&after, helper_tid, by);
            const size_t b = record_of(&before, own_tid, by);
            if (i == after.count || j == after.count || b == before.count ||
                number(&after, i, threads + by) != (int)after.count)
                continue;
            fits(&moved.tid, &n, by);
            own = i;
            other = j;
            was = b;
        }
    if (prove(&after, moved.tid == UNKNOWN ? after.count : other)) {
        free(before.at);
        free(after.at);
        return -1;
    }
    n = 0;
    for (int by = 0; by <= extra; by += 8) {
        const long more = word(&after, own, switched + by) - word(&before, was, switched + by);
        if (more >= SLEEPS && more < 10 * SLEEPS)
            fits(&moved.switches, &n, by);
    }
    if (all_kind != UNKNOWN && ask_raw("all threads, to learn the layout", all_kind, 0, &all))
        memset(&all, 0, sizeof(all)); /* then the two last fields stay unknown */
    int thread_fits = 0, flags_fit = 0;
    for (int by = 0; by <= extra; by += 8) {
        int addresses = all.count > 1, in_memory = all.count > 1;
        long last = 0;
        for (size_t i = 0; i < all.count; i++) {
            const long address = word(&all, i, thread + by), flag = word(&all, i, flags + by);
            if (all.at[i * all.size + offsetof(struct kinfo_proc, ki_stat)] == SZOMB)
                continue; /* has no thread any more */
            addresses &= (unsigned long)address >> 47 == 0x1ffff && address != last;
            in_memory &= (flag & IN_MEMORY) && !(flag >> 32);
            last = address;
        }
        if (addresses)
            fits(&moved.thread, &thread_fits, by);
        if (in_memory)
            fits(&moved.flags, &flags_fit, by);
    }
    /* What lies before a field that has not moved has not moved either. */
    if (moved.tid == 0)
        moved.cpu = 0;
    printf("  layout: records of %zu bytes, %d more than FreeBSD's; moved by: cpu %d, tid %d, switches %d, thread %d, "
           "flags %d (-1: not found)\n",
           after.size, extra, moved.cpu, moved.tid, moved.switches, moved.thread, moved.flags);
    free(before.at);
    free(after.at);
    free(all.at);
    return 0;
}

static const char *state(const struct kinfo_proc *k)
{
    static const char *const names[] = {"?", "start", "run", "sleep", "stop", "zombie", "wait", "lock"};
    const unsigned s = (unsigned char)k->ki_stat;
    return s < sizeof(names) / sizeof(*names) ? names[s] : "?";
}

/* 1, 0, or -1 when the flags have no known place.
 * Not by ki_stat: that says "stop" for every thread once the process is being stopped or killed. */
static int no_signal(const struct kinfo_proc *k)
{
    if (k->ki_kiflag & KI_LOCKBLOCK)
        return 1;
    if (k->ki_stat == SRUN || !k->ki_wchan)
        return 0;
    return moved.flags == UNKNOWN ? -1 : !(k->ki_tdflags & TDF_SINTR);
}

static int waits_for(const struct kinfo_proc *k, const char *what)
{
    return !strncmp(k->ki_wmesg, what, WMESGLEN);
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
    const struct kinfo_proc *was = before && moved.tid != UNKNOWN ? find(before, k) : NULL;
    const int kernel = no_signal(k);

    if (moved.tid != UNKNOWN)
        printf("tid=%d", (int)k->ki_tid);
    else
        printf("tid=?");
    printf(" state=%s%s", state(k), kernel > 0 ? "(no-signal)" : kernel < 0 ? "(signal?)" : "");
    printf(" wait=\"%.*s\" lock=\"%.*s\"", WMESGLEN, k->ki_wmesg, LOCKNAMELEN, k->ki_lockname);
    if (k->ki_wchan && k->ki_stat != SRUN && k->ki_stat != SLOCK)
        printf(" for=%us", k->ki_slptime);
    else
        printf(" for=?");
    if (moved.cpu == UNKNOWN)
        printf(" on=?");
    else if (k->ki_oncpu >= 0 && k->ki_stat == SRUN)
        printf(" on=%d", k->ki_oncpu);
    else
        printf(" on=-");
    if (moved.flags != UNKNOWN)
        printf(" flags=0x%lx%s", (unsigned long)k->ki_tdflags, k->ki_tdflags & TDF_BORROWING ? "(OWNER)" : "");
    else
        printf(" flags=?");
    if (was)
        printf(" ran=%lluus", (unsigned long long)(k->ki_runtime - was->ki_runtime));
    else
        printf(" ran=?");
    if (was && moved.switches != UNKNOWN)
        printf(" switched=%ld", switches(k) - switches(was));
    else
        printf(" switched=?");
    printf(" channel=%p", (void *)k->ki_wchan);
    if (moved.thread != UNKNOWN)
        printf(" thread=%p", (void *)k->ki_tdaddr);
    else
        printf(" thread=?");
    printf(" name=%.*s%.*s\n", TDNAMLEN, k->ki_tdname, (int)sizeof(k->ki_moretdname) - 1, k->ki_moretdname);
}

/* Does a thread of the process wait for the same thing? Not for sleeps by the clock: those on a CPU all share one. */
static int same_wait(const struct list *l, int pid, const struct kinfo_proc *k)
{
    if (waits_for(k, "nanslp") || waits_for(k, "pause"))
        return 0;
    for (size_t i = 0; i < l->count; i++) {
        const struct kinfo_proc *own = &l->at[i];
        if (own->ki_pid != pid)
            continue;
        if (k->ki_wchan && own->ki_wchan == k->ki_wchan && !strncmp(own->ki_wmesg, k->ki_wmesg, WMESGLEN))
            return 1;
        if ((k->ki_kiflag & KI_LOCKBLOCK) && (own->ki_kiflag & KI_LOCKBLOCK) &&
            !strncmp(own->ki_lockname, k->ki_lockname, LOCKNAMELEN))
            return 1;
    }
    return 0;
}

static void print_process(int pid)
{
    struct list samples[SAMPLES] = {0};
    struct raw raw;
    int good = 0;

    for (int i = 0; i < SAMPLES; i++) {
        if (i)
            usleep(PAUSE_US);
        if (!ask_threads("the threads of the process", pid, &raw) && !convert(raw, &samples[good]))
            good++;
    }
    if (good) {
        const struct list *last = &samples[good - 1];
        printf("-- pid=%d: %zu threads, ran= and switched= between %d samples\n", pid, last->count, good);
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
    struct raw raw;

    if (all_kind == UNKNOWN) {
        printf("-- no question gives the threads of other processes\n");
        return;
    }
    if (ask_raw("the threads of all processes", all_kind, 0, &raw) || convert(raw, &all))
        return;
    printf("-- other processes, of %zu threads: the same wait as one of pid=%d, no-signal waits, and running\n",
           all.count, pid);
    for (size_t i = 0; i < all.count; i++) {
        const struct kinfo_proc *k = &all.at[i];
        const int same = same_wait(&all, pid, k), system = !!(k->ki_flag & P_SYSTEM);
        const int locked = !!(k->ki_kiflag & KI_LOCKBLOCK), running = k->ki_stat == SRUN;
        /* the kernel's own processes sleep without signals all day */
        if (k->ki_pid == pid || k->ki_pid == getpid() ||
            !(same || locked || running || (!system && (no_signal(k) || waits_for(k, "lockf")))))
            continue;
        printf("%s pid=%d comm=%.*s ", same ? "SAME WAIT" : "other", k->ki_pid, COMMLEN, k->ki_comm);
        print_thread(k, NULL);
    }
    free(all.at);
}

int main(int argc, char **argv)
{
    const char *name = argc > 1 && argv[1][0] ? argv[1] : DEFAULT_NAME;
    struct list processes;
    struct raw raw;
    int found = 0;

    setvbuf(stdout, NULL, _IOLBF, 0);
    printf("threads: asks only, changes nothing in other processes; looks for %s\n", name);
    if (learn() || ask_raw("the processes", KERN_PROC_PROC, 0, &raw) || convert(raw, &processes))
        return 1;
    for (size_t i = 0; i < processes.count; i++) {
        const struct kinfo_proc *k = &processes.at[i];
        if (k->ki_pid == getpid() || strncmp(k->ki_comm, name, strlen(name)))
            continue;
        found++;
        printf("== pid=%d comm=%.*s threads=%d state=%s flags=0x%lx\n", k->ki_pid, COMMLEN, k->ki_comm,
               k->ki_numthreads, state(k), k->ki_flag);
        print_process(k->ki_pid);
        print_others(k->ki_pid);
    }
    if (!found) { /* a payload cannot be told another name, so say which there are */
        printf("no such process among %zu:\n", processes.count);
        for (size_t i = 0; i < processes.count; i++)
            printf("  pid=%d threads=%d comm=%.*s\n", processes.at[i].ki_pid, processes.at[i].ki_numthreads, COMMLEN,
                   processes.at[i].ki_comm);
    }
    free(processes.at);
    printf("threads: done\n");
    return found ? 0 : 2;
}
