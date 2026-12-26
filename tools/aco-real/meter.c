/* SPDX-License-Identifier: MIT
 * LD_PRELOAD library: the most memory that the heap held since meter_start(). */
#define _GNU_SOURCE
#include <errno.h>
#include <malloc.h>
#include <stdatomic.h>
#include <stddef.h>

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
