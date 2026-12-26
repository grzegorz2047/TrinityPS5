/* SPDX-License-Identifier: MIT
 * LD_PRELOAD library: malloc from the heap that the driver has on the console, the platform/src/heap.c of
 * PS5_PayloadSDK with its dlmalloc, on a small model of the console's direct memory. Only the bookkeeping is the
 * console's: a page that nobody touches costs nothing here, but it is counted.
 * PIECE: no free piece of direct memory is longer than this (bytes). LARGE_FROM: ps5_heap_large_from().
 * The built library is under the licence of the SDK. */
#define _GNU_SOURCE
#include "heap.c"
#include "ps5platform/kernel.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

/* Not through libc: the simulated GPU has an mmap() of its own, which allocates. */
#define mmap(...) ((void *)syscall(SYS_mmap, __VA_ARGS__))
#define munmap(...) (int)syscall(SYS_munmap, __VA_ARGS__)

enum { UNITS = (16ll << 30) >> 16 };
#define UNIT_BYTES ((size_t)1 << 16)
static unsigned char taken[UNITS]; /* under segment_lock, like all calls from heap.c but the first */
static size_t piece_most, longest, asked_now, asked_most;
static unsigned long long maps, unmaps, refused;
static unsigned segments_most;

int64_t sceKernelGetDirectMemorySize(void) { return (int64_t)UNITS << 16; }
int32_t sceKernelAllocateDirectMemory(int64_t from, int64_t to, size_t bytes, size_t alignment, int type, int64_t *start)
{
   const size_t units = bytes / UNIT_BYTES;
   if (piece_most && bytes > piece_most) { refused++; return -1; }
   for (size_t at = 0, run = 0; at < UNITS; at++) {
      run = taken[at] ? 0 : run + 1;
      if (run < units) continue;
      memset(taken + at + 1 - units, 1, units);
      *start = (int64_t)(at + 1 - units) << 16;
      if (bytes > longest) longest = bytes;
      return 0;
   }
   refused++;
   return -1;
}
int32_t sceKernelReleaseDirectMemory(int64_t start, size_t bytes)
{
   for (size_t i = 0; i < bytes / UNIT_BYTES; i++) if (!taken[(start >> 16) + i]) abort();
   memset(taken + (start >> 16), 0, bytes / UNIT_BYTES);
   return 0;
}
int32_t sceKernelMapDirectMemory(void **at, size_t bytes, int protection, int flags, int64_t start, size_t alignment)
{
   maps++;
   if (segment_count + 1 > segments_most) segments_most = segment_count + 1;
   return mmap(*at, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED | MAP_NORESERVE, -1, 0L) == *at ? 0 : -1;
}
int32_t sceKernelReserveVirtualRange(void **at, size_t bytes, int flags, size_t alignment)
{
   void *p = mmap(*at, bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | (flags & PS5_KERNEL_MAP_FIXED ? MAP_FIXED : MAP_FIXED_NOREPLACE), -1, 0L);
   if (p == MAP_FAILED) return -1;
   *at = p;
   return 0;
}
int32_t sceKernelMunmap(void *at, size_t bytes) { unmaps++; return munmap(at, bytes); }

extern void *__libc_malloc(size_t), *__libc_calloc(size_t, size_t), *__libc_realloc(void *, size_t), *__libc_memalign(size_t, size_t);
extern void __libc_free(void *);
void ps5p_heap_count_fallback(void);

__attribute__((constructor(101))) static void begin(void)
{
   const char *v = getenv("PIECE"), *from = getenv("LARGE_FROM");
   piece_most = v ? strtoull(v, NULL, 10) : 0;
   ps5_heap_large_from(from ? strtoull(from, NULL, 10) : 256 << 10);
}
static void *count(void *p)
{
   if (p) {
      const size_t n = ps5_heap_usable_size(p), now = __atomic_add_fetch(&asked_now, n, __ATOMIC_RELAXED);
      size_t most = __atomic_load_n(&asked_most, __ATOMIC_RELAXED);
      while (now > most && !__atomic_compare_exchange_n(&asked_most, &most, now, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED));
   }
   return p;
}
void *malloc(size_t n) { void *p = count(ps5_heap_malloc(n)); if (p) return p; ps5p_heap_count_fallback(); return __libc_malloc(n); }
void *calloc(size_t a, size_t b) { void *p = count(ps5_heap_calloc(a, b)); if (p) return p; ps5p_heap_count_fallback(); return __libc_calloc(a, b); }
void free(void *p)
{
   if (!p) return;
   if (!ps5_heap_owns(p)) { __libc_free(p); return; }
   __atomic_sub_fetch(&asked_now, ps5_heap_usable_size(p), __ATOMIC_RELAXED);
   ps5_heap_free(p);
}
size_t malloc_usable_size(void *p) { return p && ps5_heap_owns(p) ? ps5_heap_usable_size(p) : 0; }
void *realloc(void *old, size_t n)
{
   if (!old) return malloc(n);
   if (!n) n = 1;
   if (!ps5_heap_owns(old)) return __libc_realloc(old, n);
   const size_t before = ps5_heap_usable_size(old);
   void *p = ps5_heap_realloc(old, n);
   if (!p) return NULL;
   __atomic_sub_fetch(&asked_now, before, __ATOMIC_RELAXED);
   return count(p);
}
void *memalign(size_t a, size_t n) { void *p = count(ps5_heap_memalign(a, n)); if (p) return p; ps5p_heap_count_fallback(); return __libc_memalign(a, n); }
void *aligned_alloc(size_t a, size_t n) { return memalign(a, n); }
int posix_memalign(void **out, size_t a, size_t n) { void *p = memalign(a, n); if (!p) return ENOMEM; *out = p; return 0; }

/* The peaks are those since the last call. */
int heap_line(char *text, size_t size)
{
   static unsigned long long maps_before, unmaps_before;
   struct ps5_heap_stats s;
   ps5_heap_stats(&s);
   const double M = 1 << 20;
   const int n = snprintf(text, size, "asked-most %.1f mapped-most %.1f mapped-after %.1f used-after %.1f MiB, maps %llu unmaps %llu, longest %.1f MiB, segments %u, refused %llu, libc %llu",
      asked_most / M, s.peak_bytes / M, s.mapped_bytes / M, asked_now / M, maps - maps_before, unmaps - unmaps_before, longest / M, segments_most, refused, s.libc_fallbacks);
   maps_before = maps; unmaps_before = unmaps;
   asked_most = asked_now; peak_bytes = mapped_bytes; longest = 0; segments_most = segment_count;
   if (getenv("TRIM")) {
      ps5_heap_trim();
      const int m = snprintf(text + n, size - n, ", after a trim %.1f MiB", mapped_bytes / M);
      peak_bytes = mapped_bytes;
      return n + m;
   }
   return n;
}
