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
 * The console's kernel is not quite FreeBSD's: its records are 8 bytes longer, and it does not know every question. So
 * nothing is taken for granted, and what is surely known comes first:
 *   1. The list of processes, asked for while this program's own first thread sleeps in a known way. Its own record
 *      proves where the fields up to ki_comm are. If they are elsewhere, it says where and stops.
 *   2. The first thread of the process, from that same list.
 *   3. Which question gives all threads, see choose(), and where the later fields are, see learn(). A field that cannot
 *      be placed is printed as ?, and nothing found here keeps the rest from being printed.
 *   4. All threads of the process, twice, and those of others that may matter.
 *
 * Usage: threads [start of the process's name]. A payload gets no arguments; then it looks for DEFAULT_NAME.
 * Ends with 0; 1: the layout is not known; 2: no such process; 3: there is one, but the list of its threads is incomplete.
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
#include <time.h>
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

enum { PAUSE_US = 1500 * 1000 };

/* Records as the kernel gives them. */
struct raw {
    char *at;
    size_t count;
    size_t size; /* of one record */
};

/* Records in FreeBSD's layout. */
struct list {
    struct kinfo_proc *at;
    size_t count;
};

/* How far the fields have moved that lie behind ki_comm, the last one whose place is proved; UNKNOWN: not found. */
enum { UNKNOWN = -1, MOST_EXTRA = 64 };
static struct {
    int cpu, tid, switches, thread, flags;
} moved = {UNKNOWN, UNKNOWN, UNKNOWN, UNKNOWN, UNKNOWN};
static size_t learnt_size; /* of the records it was learnt from */
static int channels_hidden, times_known;

/* The questions that may give threads. The first two are for all processes. */
enum { ALL_WAYS = 2 };
static const struct way {
    int kind;
    enum { NOTHING, PID, UID, RUID, GID, GROUP, SESSION } by;
} ways[] = {
    {KERN_PROC_ALL, NOTHING},
    {KERN_PROC_PROC | KERN_PROC_INC_THREAD, NOTHING},
    {KERN_PROC_PID | KERN_PROC_INC_THREAD, PID},
    {KERN_PROC_UID | KERN_PROC_INC_THREAD, UID},
    {KERN_PROC_RUID | KERN_PROC_INC_THREAD, RUID},
    {KERN_PROC_RGID | KERN_PROC_INC_THREAD, GID},
    {KERN_PROC_PGRP | KERN_PROC_INC_THREAD, GROUP},
    {KERN_PROC_SESSION | KERN_PROC_INC_THREAD, SESSION},
};
static const struct way *way; /* the one that is used */

static int question(int kind, int argument, void *buffer, size_t *size)
{
    int mib[4] = {CTL_KERN, KERN_PROC, kind, argument};
#ifdef TEST_KNOWS /* for the test: the only kinds that a kernel knows, as a set of bits */
    if (!((TEST_KNOWS) >> kind & 1)) {
        errno = ENOENT;
        return -1;
    }
#endif
#ifdef TEST_NO_READ /* for the test: it gives the size, but not the records */
    if (kind == TEST_NO_READ && buffer) {
        errno = EPERM;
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

#ifdef TEST_EDIT
/* For the test: answers that another kernel might give. */
static void edit(struct raw *raw, int kind)
{
    static int edited;
    size_t kept = 0;
    int last = -1;

    for (size_t i = 0; i < raw->count; i++) {
        struct kinfo_proc *k = (void *)(raw->at + i * raw->size);
        if (strchr(TEST_EDIT, 'c'))
            k->ki_wchan = NULL; /* channels are hidden */
        if (strchr(TEST_EDIT, 'n'))
            memset(k->ki_tdname, 0, sizeof(k->ki_tdname)); /* the names of threads are not known */
        if (strchr(TEST_EDIT, 't'))
            k->ki_tid += 7; /* the numbers of threads are others than a program is told */
        if (kind == KERN_PROC_ALL && strchr(TEST_EDIT, 'o') && k->ki_pid != getpid())
            continue; /* a program sees its own threads only */
        if (kind == KERN_PROC_PROC && strchr(TEST_EDIT, 'f') && k->ki_pid == getpid()) {
            /* new threads come first: that is the one that asks, and the second time the one that sleeps */
            const int asleep = edited++;
            k->ki_stat = asleep ? SSLEEP : SRUN;
            k->ki_wchan = asleep ? k : NULL;
            k->ki_slptime = (u_int)asleep;
            snprintf(k->ki_wmesg, sizeof(k->ki_wmesg), "%s", asleep ? "nanslp" : "");
            snprintf(k->ki_tdname, sizeof(k->ki_tdname), "%s", asleep ? "threads-main" : "threads");
        }
        if (kind == KERN_PROC_ALL && strchr(TEST_EDIT, 'l') && k->ki_pid != getpid() && k->ki_pid == last)
            continue; /* only one thread of others */
        if (kind == KERN_PROC_ALL && strchr(TEST_EDIT, 'p') && k->ki_pid == last)
            continue; /* "all" is one record for each process */
        last = k->ki_pid;
        memmove(raw->at + kept++ * raw->size, k, raw->size);
    }
    raw->count = kept;
}
#endif

/* Every stage is printed before it starts: if the kernel does not come back, the last line says from where. */
static int ask(const char *what, int kind, int argument, struct raw *out)
{
    memset(out, 0, sizeof(*out));
    printf("asking for %s (kind %d)\n", what, kind);
    for (int attempt = 0; attempt < 5; attempt++) {
        size_t size = 0;
        if (question(kind, argument, NULL, &size)) {
            printf("  no size: %s (%d)\n", strerror(errno), errno);
            return -1;
        }
        size += (size / 4 + 16 * sizeof(struct kinfo_proc)) << attempt; /* threads may start in between */
        printf("  fetching up to %zu bytes\n", size); /* takes one lock more than the question for the size */
        char *buffer = malloc(size);
        if (!buffer) {
            printf("  no memory for them\n");
            return -1;
        }
        if (!question(kind, argument, buffer, &size)) {
            int record = (int)sizeof(struct kinfo_proc);
            if (size >= sizeof(record))
                memcpy(&record, buffer, sizeof(record));
            if (record < (int)sizeof(struct kinfo_proc) || record > (int)sizeof(struct kinfo_proc) + MOST_EXTRA ||
                record % 8 || size % (size_t)record) {
                printf("  records of %d bytes, %zu in all; expected %zu each\n", record, size,
                       sizeof(struct kinfo_proc));
                free(buffer);
                return -1;
            }
            out->at = buffer;
            out->size = (size_t)record;
            out->count = size / out->size;
            printf("  got %zu records\n", out->count);
#ifdef TEST_EDIT
            edit(out, kind);
#endif
#ifdef TEST_GAP_AT
            widen(out);
#endif
            return 0;
        }
        const int error = errno;
        free(buffer);
        printf("  no records: %s (%d)\n", strerror(error), error);
        if (error != ENOMEM)
            return -1;
    }
    return -1;
}

static void forget(struct raw *raw)
{
    free(raw->at);
    memset(raw, 0, sizeof(*raw));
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

static int pid_of(const struct raw *raw, size_t record)
{
    return number(raw, record, offsetof(struct kinfo_proc, ki_pid));
}

static void keep_only(struct raw *raw, int pid)
{
    size_t kept = 0;
    for (size_t i = 0; i < raw->count; i++)
        if (pid_of(raw, i) == pid)
            memmove(raw->at + kept++ * raw->size, raw->at + i * raw->size, raw->size);
    raw->count = kept;
}

/* The threads of the process that a record belongs to; NULL: of this program. */
static int ask_threads(const char *what, const struct kinfo_proc *of, struct raw *out)
{
    const int pid = of ? of->ki_pid : getpid();
    int argument = 0;

    switch (way->by) {
    case NOTHING: break;
    case PID: argument = pid; break;
    case UID: argument = (int)(of ? of->ki_uid : geteuid()); break;
    case RUID: argument = (int)(of ? of->ki_ruid : getuid()); break;
    case GID: argument = (int)(of ? of->ki_rgid : getgid()); break;
    case GROUP: argument = of ? of->ki_pgid : getpgrp(); break;
    case SESSION: argument = of ? of->ki_sid : getsid(0); break;
    }
    if (of)
        printf("for pid=%d, ", pid);
    if (ask(what, way->kind, argument, out))
        return -1;
    keep_only(out, pid);
    return 0;
}

/* What has no known place stays 0. */
static int convert(const struct raw *raw, struct list *out)
{
    const size_t known = offsetof(struct kinfo_proc, ki_emul);

    out->count = 0;
    out->at = calloc(raw->count ? raw->count : 1, sizeof(*out->at));
    if (!out->at)
        return -1;
    out->count = raw->count;
    for (size_t i = 0; i < raw->count; i++) {
        const char *from = raw->at + i * raw->size;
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
    return 0;
}

/* Where a known value stands in a record. */
static size_t places(const struct raw *raw, size_t record, const char *what, const void *value, size_t bytes, int print)
{
    size_t found = 0;

    if (print)
        printf("  %s is at", what);
    for (size_t at = 0; at + bytes <= raw->size; at += bytes == sizeof(int) ? sizeof(int) : 1)
        if (!memcmp(raw->at + record * raw->size + at, value, bytes)) {
            if (print)
                printf(" %zu", at);
            found++;
        }
    if (print)
        printf("%s\n", found ? "" : " no place");
    return found;
}

/* One of this program's OWN records in full, to work out the layout from the report. */
static void dump_own(const struct raw *raw, size_t record)
{
    printf("  own record, words that are not 0:");
    for (size_t at = 0; at + 8 <= raw->size; at += 8)
        if (word(raw, record, at))
            printf(" %zu:%lx", at, (unsigned long)word(raw, record, at));
    printf("\n");
}

static const char main_name[] = "threads-main", helper_name[] = "threads-helper";
static volatile int helper_tid;

/* A thread that does what is known: it has a name, and it sleeps. */
static void *helper(void *unused)
{
    (void)unused;
    helper_tid = pthread_getthreadid_np();
    for (;;)
        sleep(1000);
    return NULL;
}

static struct raw processes;
static int processes_failed;

static void *ask_processes(void *unused)
{
    (void)unused;
    usleep(1300 * 1000); /* so that the thread that sleeps has done so for a second */
    processes_failed = ask("the processes", KERN_PROC_PROC, 0, &processes);
    return NULL;
}

static void *sleeper(void *unused)
{
    (void)unused;
    for (;;)
        sleep(1000);
    return NULL;
}

/*
 * Asks for the processes. Such a record tells of the first thread of a process. That is the one that sleeps here: this
 * program's own first one, or, should the kernel put new threads first, a new one.
 */
static int ask_while_first_sleeps(int new_first)
{
    pthread_t made;

    forget(&processes);
    pthread_set_name_np(pthread_self(), new_first ? "threads-asks" : main_name);
    if (pthread_create(&made, NULL, new_first ? sleeper : ask_processes, NULL)) {
        printf("a thread did not start\n");
        return -1;
    }
    if (new_first) {
        pthread_set_name_np(made, main_name);
        ask_processes(NULL);
    } else {
        sleep(3);
        pthread_join(made, NULL);
    }
    return processes_failed;
}

/* Its own record proves the fields up to ki_comm, before a word is said about another process. */
static int check_own_record(void)
{
    const int pid = getpid(), parent = getppid();
    size_t own = 0, unnamed = 0;
    int wrong = 0;
    struct kinfo_proc k;

    while (own < processes.count && pid_of(&processes, own) != pid)
        own++;
    if (own == processes.count) {
        printf("  no process has this program's number, %d, where it should be\n", pid);
        for (own = 0; own < processes.count; own++) /* it has to be found by its name then */
            if (places(&processes, own, "", main_name, sizeof(main_name) - 1, 0) &&
                places(&processes, own, "", &pid, sizeof(pid), 0))
                break;
        if (own == processes.count)
            return -1;
        wrong++;
    }
    memset(&k, 0, sizeof(k));
    memcpy(&k, processes.at + own * processes.size, offsetof(struct kinfo_proc, ki_emul));
    printf("  own first thread: parent=%d state=%d wait=\"%.*s\" for=%us name=%.*s comm=%.*s\n", k.ki_ppid, k.ki_stat,
           WMESGLEN, k.ki_wmesg, k.ki_slptime, TDNAMLEN, k.ki_tdname, COMMLEN, k.ki_comm);
    if (k.ki_stat != SSLEEP || k.ki_wmesg[0] <= ' ' || k.ki_wmesg[0] > '~' || k.ki_lockname[0] ||
        (strncmp(k.ki_wmesg, "nanslp", WMESGLEN) && places(&processes, own, "", "nanslp", 6, 0))) {
        printf("  a thread that sleeps does not look like one\n");
        wrong++;
    }
    const int named = !strncmp(k.ki_tdname, main_name, TDNAMLEN);
    if (!named) {
        const int elsewhere = !!places(&processes, own, "", main_name, sizeof(main_name) - 1, 0);
        printf("  the thread's name is %s\n", elsewhere ? "in another place" : "not in the record");
        wrong += elsewhere;
    }
    if (k.ki_ppid != parent && k.ki_ppid != getppid()) {
        printf("  the parent should be %d%s\n", parent, named ? "; the rest fits, so this is not taken for a fault" : "");
        wrong += !named;
    }
    for (size_t i = 0; i < processes.count; i++) {
        const char c = processes.at[i * processes.size + offsetof(struct kinfo_proc, ki_comm)];
        unnamed += c < ' ' || c > '~';
    }
    if (unnamed > processes.count / 10) {
        printf("  %zu of %zu processes have no name where it should be\n", unnamed, processes.count);
        wrong++;
    }
    channels_hidden = !k.ki_wchan;
    times_known = k.ki_slptime >= 1 && k.ki_slptime <= 60;
    printf("  records of %zu bytes; channels %s, times of sleep %s\n", processes.size, channels_hidden ? "hidden" : "shown",
           times_known ? "right" : "not right");
    if (!wrong)
        return 0;
    places(&processes, own, "the process number", &pid, sizeof(pid), 1);
    places(&processes, own, "the parent's number", &parent, sizeof(parent), 1);
    places(&processes, own, "the thread's name", main_name, sizeof(main_name) - 1, 1);
    places(&processes, own, "\"nanslp\"", "nanslp", 6, 1);
    dump_own(&processes, own);
    return -1;
}

static int prove(void)
{
    if (!ask_while_first_sleeps(0) && !check_own_record())
        return 0;
    printf("once more, with a new thread that sleeps while this one asks\n");
    if (!ask_while_first_sleeps(1) && !check_own_record())
        return 0;
    printf("  nothing is said about other processes, for the layout is not known\n");
    return -1;
}

/* Finds a question that gives threads: at least two of this program's, and those of the process that is looked for. */
static void choose(const struct kinfo_proc *target)
{
    for (size_t i = 0; i < sizeof(ways) / sizeof(*ways) && !way; i++) {
        struct raw raw;
        size_t own = 0, of_target = 0, others = 0;

        way = &ways[i];
        if (i < ALL_WAYS) {
            if (!ask("all threads", way->kind, 0, &raw)) {
                for (size_t j = 0; j < raw.count; j++) {
                    own += pid_of(&raw, j) == getpid();
                    others += pid_of(&raw, j) != getpid();
                    of_target += target && pid_of(&raw, j) == target->ki_pid;
                }
                printf("  %zu records, %zu of this program, %zu of the process looked for\n", raw.count, own,
                       of_target);
            }
        } else {
            if (!ask_threads("this program's own threads", NULL, &raw)) {
                own = others = raw.count;
                printf("  %zu records of this program\n", own);
            }
            forget(&raw);
            if (target && !ask_threads("the threads of the process", target, &raw))
                of_target = raw.count;
        }
        forget(&raw);
        if ((own < 2 && of_target < 2) || !others || (target && !of_target))
            way = NULL;
    }
    if (way)
        printf("  threads are asked for with kind %d\n", way->kind);
    else
        printf("  no question gives the threads\n");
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
 * Finds the later fields by what is known of them: this program knows the numbers of two of its threads and how many
 * the kernel lists; this thread switches at least as often as it sleeps; the flags of one that sleeps and one that runs
 * differ in a known way; the address of a thread is in the kernel, and no two are the same.
 */
static void learn(void)
{
    enum { IN_MEMORY = 4 };
    const size_t threads = offsetof(struct kinfo_proc, ki_numthreads);
    const size_t switched = offsetof(struct kinfo_proc, ki_rusage.ru_nvcsw);
    const size_t thread = offsetof(struct kinfo_proc, ki_tdaddr), flags = offsetof(struct kinfo_proc, ki_tdflags);
    const int own_tid = pthread_getthreadid_np();
    struct raw before, after = {0};
    struct timespec start, now;
    int n = 0, sleeps = 0;

    if (!way || ask_threads("this program's own threads", NULL, &before))
        return;
    printf("  sleeping shortly, for up to 3 s\n");
    clock_gettime(CLOCK_MONOTONIC, &start);
    do {
        usleep(1000);
        clock_gettime(CLOCK_MONOTONIC, &now);
    } while (++sleeps < 1100 && now.tv_sec - start.tv_sec < 3);
    if (!ask_threads("them again", NULL, &after) && after.count && before.size == after.size) {
        const int extra = (int)(after.size - sizeof(struct kinfo_proc));
        size_t own = after.count, was = 0, other = after.count;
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
        n = 0;
        int thread_fits = 0, flags_fit = 0;
        for (int by = 0; by <= extra && moved.tid != UNKNOWN; by += 8) {
            const long more = word(&after, own, switched + by) - word(&before, was, switched + by);
            const unsigned long running = (unsigned long)word(&after, own, flags + by);
            const unsigned long asleep = (unsigned long)word(&after, other, flags + by);
            int addresses = 1;
            if (more >= sleeps && more < 10L * sleeps + 100)
                fits(&moved.switches, &n, by);
            if ((running & (IN_MEMORY | TDF_SINTR)) == IN_MEMORY && !(running >> 32) && !(asleep >> 32) &&
                (asleep & (IN_MEMORY | TDF_SINTR)) == (IN_MEMORY | TDF_SINTR))
                fits(&moved.flags, &flags_fit, by);
            for (size_t i = 0; i < after.count; i++) {
                addresses &= (unsigned long)word(&after, i, thread + by) >> 47 == 0x1ffff;
                for (size_t j = 0; j < i; j++)
                    addresses &= word(&after, i, thread + by) != word(&after, j, thread + by);
            }
            if (addresses)
                fits(&moved.thread, &thread_fits, by);
        }
        learnt_size = after.size;
        /* What lies before a field that has not moved has not moved either. */
        if (moved.tid == 0)
            moved.cpu = 0;
        printf("  layout: records of %zu bytes, %d more than FreeBSD's; moved by: cpu %d, tid %d, switches %d, "
               "thread %d, flags %d (-1: not found)\n",
               after.size, extra, moved.cpu, moved.tid, moved.switches, moved.thread, moved.flags);
        if (moved.tid == UNKNOWN || moved.switches == UNKNOWN || moved.thread == UNKNOWN || moved.flags == UNKNOWN) {
            printf("  this thread is %d, the helper %d\n", own_tid, helper_tid);
            for (size_t i = 0; i < after.count; i++)
                dump_own(&after, i);
        }
    }
    forget(&before);
    forget(&after);
}

static const char *state(const struct kinfo_proc *k)
{
    static const char *const names[] = {"?", "start", "run", "sleep", "stop", "zombie", "wait", "lock"};
    const unsigned s = (unsigned char)k->ki_stat;
    return s < sizeof(names) / sizeof(*names) ? names[s] : "?";
}

static int waits(const struct kinfo_proc *k)
{
    return k->ki_stat != SRUN && k->ki_stat != SLOCK && (k->ki_wchan || (channels_hidden && k->ki_wmesg[0]));
}

/* 1, 0, or -1 when the flags have no known place.
 * Not by ki_stat: that says "stop" for every thread once the process is being stopped or killed. */
static int no_signal(const struct kinfo_proc *k)
{
    if (k->ki_kiflag & KI_LOCKBLOCK)
        return 1;
    if (!waits(k))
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
    if (times_known && waits(k))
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

/* 2: a thread of the process waits for the same thing, 1: for a lock of the same name. Not for sleeps by the clock: those on a CPU all share one. */
static int same_wait(const struct list *l, int pid, const struct kinfo_proc *k)
{
    if (waits_for(k, "nanslp") || waits_for(k, "pause"))
        return 0;
    int same = 0;
    for (size_t i = 0; i < l->count; i++) {
        const struct kinfo_proc *own = &l->at[i];
        if (own->ki_pid != pid)
            continue;
        if (k->ki_wchan && own->ki_wchan == k->ki_wchan && !strncmp(own->ki_wmesg, k->ki_wmesg, WMESGLEN))
            return 2;
        if ((k->ki_kiflag & KI_LOCKBLOCK) && (own->ki_kiflag & KI_LOCKBLOCK) &&
            !strncmp(own->ki_lockname, k->ki_lockname, LOCKNAMELEN))
            same = 1;
    }
    return same;
}

static int print_sample(const struct kinfo_proc *of, const struct list *sample, const struct list *before)
{
    const int all = moved.tid == UNKNOWN || !sample->count ? 0 : sample->at[0].ki_numthreads;

    printf("-- pid=%d: %zu threads%s\n", of->ki_pid, sample->count, before ? ", ran= and switched= since the first time" : "");
    for (size_t i = 0; i < sample->count; i++)
        print_thread(&sample->at[i], before);
    if (sample->count && (!all || (size_t)all == sample->count))
        return 0;
    printf("  INCOMPLETE: the process has %d threads\n", all);
    return -1;
}

/* Each sample is printed at once, for the kernel may not come back from the next question. */
static int print_process(const struct kinfo_proc *of)
{
    struct list first = {0}, second = {0};
    struct raw raw;
    int bad;

    if (ask_threads("its threads", of, &raw))
        return -1;
    bad = convert(&raw, &first);
    forget(&raw);
    if (!bad)
        bad = print_sample(of, &first, NULL);
    usleep(PAUSE_US);
    if (ask_threads("its threads again", of, &raw)) {
        bad = -1;
    } else {
        if (convert(&raw, &second) || print_sample(of, &second, &first))
            bad = -1;
        forget(&raw);
    }
    free(first.at);
    free(second.at);
    return bad;
}

/* The holder of a lock may be in another process, such as the one that serves files. */
static void print_others(const struct list *all, int pid)
{
    printf("-- other processes, of %zu records: the same wait as one of pid=%d, no-signal waits, and running\n", all->count,
           pid);
    for (size_t i = 0; i < all->count; i++) {
        const struct kinfo_proc *k = &all->at[i];
        const int same = same_wait(all, pid, k), system = !!(k->ki_flag & P_SYSTEM);
        const int locked = !!(k->ki_kiflag & KI_LOCKBLOCK), running = k->ki_stat == SRUN;
        /* the kernel's own processes sleep without signals all day */
        if (k->ki_pid == pid || k->ki_pid == getpid() ||
            !(same || locked || running || (!system && (no_signal(k) > 0 || waits_for(k, "lockf")))))
            continue;
        printf("%s pid=%d comm=%.*s ", same == 2 ? "SAME WAIT" : same ? "SAME LOCK NAME" : "other",
               k->ki_pid, COMMLEN, k->ki_comm);
        print_thread(k, NULL);
    }
}

static int is_target(const struct kinfo_proc *k, const char *name)
{
    return k->ki_pid != getpid() && !strncmp(k->ki_comm, name, strlen(name));
}

/* If none has the name: the one with the most threads, for a payload cannot be told another name. */
static void print_largest(const struct list *known, const struct list *all)
{
    const struct kinfo_proc *largest = NULL;
    size_t most = 0;

    for (size_t i = 0; i < known->count; i++) {
        size_t threads = 0;
        for (size_t j = 0; j < all->count; j++)
            threads += all->at[j].ki_pid == known->at[i].ki_pid;
        if (threads > most && !(known->at[i].ki_flag & P_SYSTEM) && known->at[i].ki_pid != getpid()) {
            most = threads;
            largest = &known->at[i];
        }
    }
    if (!largest)
        return;
    printf("== NOT the one looked for, only the largest: pid=%d comm=%.*s\n", largest->ki_pid, COMMLEN, largest->ki_comm);
    for (size_t j = 0; j < all->count; j++)
        if (all->at[j].ki_pid == largest->ki_pid)
            print_thread(&all->at[j], NULL);
}

int main(int argc, char **argv)
{
    const char *name = argc > 1 && argv[1][0] ? argv[1] : DEFAULT_NAME;
    const struct kinfo_proc *target = NULL;
    struct list early, known, all = {0};
    struct raw raw;
    pthread_t made;
    int missing = 0;

    setvbuf(stdout, NULL, _IOLBF, 0);
    printf("threads: asks only, changes nothing in other processes; looks for %s\n", name);
    if (prove() || convert(&processes, &early))
        return 1;
    for (size_t i = 0; i < early.count; i++)
        if (is_target(&early.at[i], name)) {
            target = &early.at[i];
            printf("== pid=%d comm=%.*s state=%s flags=0x%lx, its first thread:\n", target->ki_pid, COMMLEN,
                   target->ki_comm, state(target), target->ki_flag);
            print_thread(target, NULL);
        }
    if (!target)
        printf("no such process among %zu\n", early.count);

    if (pthread_create(&made, NULL, helper, NULL))
        printf("the helper thread did not start\n");
    else
        pthread_set_name_np(made, helper_name);
    for (int i = 0; i < 1000 && !helper_tid; i++)
        usleep(1000);
    choose(target);
    learn();
    if (learnt_size && learnt_size != processes.size) {
        printf("  records of two sizes; the later fields are not used\n");
        moved.cpu = moved.tid = moved.switches = moved.thread = moved.flags = UNKNOWN;
    }
    if (convert(&processes, &known)) /* once more, for the later fields have places now */
        return 1;
    for (size_t i = 0; i < known.count; i++)
        if (is_target(&known.at[i], name) && (!way || print_process(&known.at[i])))
            missing++;
    if (way && way->by == NOTHING && !ask("the threads of all processes", way->kind, 0, &raw)) {
        if (convert(&raw, &all))
            all.count = 0;
        forget(&raw);
    }
    /* without a list of all threads there is still the first one of each process */
    if (!all.count)
        printf("-- of other processes only the first threads are known\n");
    if (target)
        for (size_t i = 0; i < known.count; i++) {
            if (is_target(&known.at[i], name))
                print_others(all.count ? &all : &known, known.at[i].ki_pid);
        }
    else
        print_others(all.count ? &all : &known, 0);
    if (!target)
        print_largest(&known, &all);
    if (!target || !all.count)
        for (size_t i = 0; i < known.count; i++) {
            printf("process pid=%d comm=%.*s first: ", known.at[i].ki_pid, COMMLEN, known.at[i].ki_comm);
            print_thread(&known.at[i], NULL);
        }
    free(all.at);
    printf("threads: done%s\n", missing ? ", INCOMPLETE" : "");
    return !target ? 2 : missing ? 3 : 0;
}
