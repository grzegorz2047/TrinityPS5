/* SPDX-License-Identifier: MIT
 * LD_PRELOAD library: the most memory that the heap held since meter_start(), and the walks that the driver "checked" reports. */
#define _GNU_SOURCE
#include <errno.h>
#include <malloc.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdio.h>

extern void *__libc_malloc(size_t), *__libc_calloc(size_t, size_t), *__libc_realloc(void *, size_t), *__libc_memalign(size_t, size_t);
extern void __libc_free(void *);
static atomic_size_t now, base, peak;

static void *add(void *p)
{
   if (p) {
      const size_t size = malloc_usable_size(p), n = atomic_fetch_add(&now, size) + size;
      size_t most = atomic_load(&peak);
      while (n > most && !atomic_compare_exchange_weak(&peak, &most, n));
   }
   return p;
}
static void sub(void *p) { if (p) atomic_fetch_sub(&now, malloc_usable_size(p)); }
void *malloc(size_t n) { return add(__libc_malloc(n)); }
void *calloc(size_t a, size_t b) { return add(__libc_calloc(a, b)); }
void free(void *p) { sub(p); __libc_free(p); }
void *realloc(void *old, size_t n)
{
   const size_t before = old ? malloc_usable_size(old) : 0;
   void *p = __libc_realloc(old, n);
   if (p || !n) atomic_fetch_sub(&now, before);
   return add(p);
}
void *memalign(size_t a, size_t n) { return add(__libc_memalign(a, n)); }
void *aligned_alloc(size_t a, size_t n) { return memalign(a, n); }
int posix_memalign(void **out, size_t a, size_t n) { void *p = memalign(a, n); if (!p) return ENOMEM; *out = p; return 0; }
void meter_start(void) { atomic_store(&base, now); atomic_store(&peak, now); }
size_t meter_peak(void) { return peak - base; }

/* Walks from loop header phis: kind 0 asks for low zero bits, kind 1 for an upper bound. bins[i]: walks of less than 2^i values. */
static struct { atomic_ullong walks, visited, cut; atomic_uint most; atomic_ullong bins[33]; } kinds[2];
static atomic_ullong clears;
void meter_clear(void) { atomic_fetch_add(&clears, 1); }
void meter_walk(int kind, unsigned visited, int cut)
{
   unsigned most = atomic_load(&kinds[kind].most);
   while (visited > most && !atomic_compare_exchange_weak(&kinds[kind].most, &most, visited));
   atomic_fetch_add(&kinds[kind].walks, 1); atomic_fetch_add(&kinds[kind].visited, visited); atomic_fetch_add(&kinds[kind].cut, cut);
   atomic_fetch_add(&kinds[kind].bins[visited ? 32 - __builtin_clz(visited) : 0], 1);
}
int meter_walks(char *s, size_t n)
{
   if (!kinds[0].walks && !kinds[1].walks && !clears) return 0;
   int at = snprintf(s, n, "walks: clears %llu", (unsigned long long)clears);
   for (int k = 0; k < 2; k++) {
      at += snprintf(s + at, n - at, " | %s %llu %llu %llu %u", k ? "bound" : "bits", (unsigned long long)kinds[k].walks,
                     (unsigned long long)kinds[k].visited, (unsigned long long)kinds[k].cut, (unsigned)kinds[k].most);
      for (int i = 0; i < 33; i++) if (kinds[k].bins[i]) at += snprintf(s + at, n - at, " %d:%llu", i, (unsigned long long)kinds[k].bins[i]);
   }
   return at;
}
