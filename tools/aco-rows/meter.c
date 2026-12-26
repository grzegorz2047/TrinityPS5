/* SPDX-License-Identifier: MIT
 * LD_PRELOAD library: the heap's peak, and the three largest blocks with their callers. compile.c
 * calls meter_start() and meter_print() around each pipeline when this library is there. */
#define _GNU_SOURCE
#include <errno.h>
#include <execinfo.h>
#include <link.h>
#include <malloc.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

extern void *__libc_malloc(size_t), *__libc_calloc(size_t, size_t), *__libc_realloc(void *, size_t), *__libc_memalign(size_t, size_t);
extern void __libc_free(void *);

enum { TOP = 3, DEPTH = 24 };
static pthread_mutex_t lock = PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;
static size_t now, base, peak;
static struct { size_t size; int n; void *pc[DEPTH]; } top[TOP];
static __thread int inside;
static size_t seen;
static int peak_n;
static void *peak_pc[DEPTH];

static void add(void *p, size_t asked)
{
   if (!p) return;
   void *pc[DEPTH];
   int n = 0;
   if (asked >= 256 * 1024 && !inside) { inside = 1; n = backtrace(pc, DEPTH); inside = 0; }
   pthread_mutex_lock(&lock);
   now += malloc_usable_size(p);
   if (now > peak) {
      peak = now;
      if (now > seen + 1024 * 1024 && !inside) {
         seen = now;
         inside = 1; peak_n = backtrace(peak_pc, DEPTH); inside = 0;
      }
   }
   if (n) {
      /* One entry for each caller: a buffer that doubles counts once, with its largest size. */
      int same = -1, least = 0;
      for (int i = 0; i < TOP; i++) {
         if (top[i].n == n && !memcmp(top[i].pc, pc, n * sizeof(*pc))) same = i;
         if (top[i].size < top[least].size) least = i;
      }
      int at = same >= 0 ? same : least;
      if (asked > top[at].size) { top[at].size = asked; top[at].n = n; memcpy(top[at].pc, pc, n * sizeof(*pc)); }
   }
   pthread_mutex_unlock(&lock);
}
static void sub(void *p)
{
   if (!p) return;
   pthread_mutex_lock(&lock); now -= malloc_usable_size(p); pthread_mutex_unlock(&lock);
}
void *malloc(size_t n) { void *p = __libc_malloc(n); add(p, n); return p; }
void *calloc(size_t a, size_t b) { void *p = __libc_calloc(a, b); add(p, a * b); return p; }
void free(void *p) { sub(p); __libc_free(p); }
void *realloc(void *o, size_t n) { sub(o); void *p = __libc_realloc(o, n); add(p ? p : (n ? o : NULL), n); return p; }
void *memalign(size_t a, size_t n) { void *p = __libc_memalign(a, n); add(p, n); return p; }
void *aligned_alloc(size_t a, size_t n) { return memalign(a, n); }
int posix_memalign(void **out, size_t a, size_t n) { void *p = memalign(a, n); if (!p) return ENOMEM; *out = p; return 0; }

void meter_start(void)
{
   pthread_mutex_lock(&lock); base = peak = seen = now; peak_n = 0; memset(top, 0, sizeof(top)); pthread_mutex_unlock(&lock);
}
static void frames(void **pc, int n)
{
   for (int k = 0; k < n; k++) {
      Dl_info d; struct link_map *m;
      if (dladdr1(pc[k], &d, (void **)&m, RTLD_DL_LINKMAP) && m->l_name && strstr(m->l_name, "/out/"))
         fprintf(stderr, " %lx", (unsigned long)((char *)pc[k] - (char *)m->l_addr) - 1);
   }
   fputc('\n', stderr);
}
void meter_print(const char *name)
{
   size_t p = peak - base;
   fprintf(stderr, "atpeak %s", name);
   frames(peak_pc, peak_n);
   for (int i = 0; i < TOP; i++) {
      if (!top[i].size) continue;
      fprintf(stderr, "meter %s peak %zu block %zu", name, p, top[i].size);
      for (int k = 0; k < top[i].n; k++) {
         Dl_info d; struct link_map *m;
         if (dladdr1(top[i].pc[k], &d, (void **)&m, RTLD_DL_LINKMAP) && m->l_name && strstr(m->l_name, "/out/"))
            fprintf(stderr, " %lx", (unsigned long)((char *)top[i].pc[k] - (char *)m->l_addr) - 1);
      }
      fputc('\n', stderr);
   }
}
