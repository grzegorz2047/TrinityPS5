/* SPDX-License-Identifier: MIT
 * What is known about the console's heap from its source has to come out of the model. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MiB (1 << 20)
static int (*report)(char *, size_t);
static double mapped, most, after; static unsigned long long maps, unmaps; static int bad;
static void look(const char *what)
{
   char t[512]; double asked, used, longest;
   report(t, sizeof(t));
   if (sscanf(t, "asked-most %lf mapped-most %lf mapped-after %lf used-after %lf MiB, maps %llu unmaps %llu, longest %lf", &asked, &most, &after, &used, &maps, &unmaps, &longest) != 7) exit(1);
   printf("%-34s %s\n", what, t);
}
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); bad = 1; } } while (0)
static void blocks(size_t n, int count, double each, int stays, const char *what)
{
   static void *p[64];
   mapped = after;
   for (int i = 0; i < count; i++) { p[i] = malloc(n); memset(p[i], i, n < 4096 ? n : 4096); }
   for (int i = 0; i < count; i++) free(p[i]);
   look(what);
   CHECK(most - mapped >= each * count - 6 && most - mapped <= each * count + 6);
   CHECK(stays ? after - mapped > each * count / 2 : after - mapped < 0.1);
}
static void *worker(void *p)
{
   unsigned r = (unsigned)(size_t)p; unsigned char *b[200] = {0}; size_t n[200];
   for (int i = 0; i < 60000; i++) {
      const int k = rand_r(&r) % 200;
      if (b[k]) { for (size_t j = 0; j < n[k]; j += 509) if (b[k][j] != (unsigned char)(k + (size_t)p)) { bad = 1; return NULL; } free(b[k]); b[k] = NULL; }
      else { n[k] = rand_r(&r) % (i % 100 ? 3000 : 3 * MiB) + 1; b[k] = malloc(n[k]); memset(b[k], k + (size_t)p, n[k]); if (i % 7 == 0) { b[k] = realloc(b[k], n[k] * 2); memset(b[k] + n[k], k + (size_t)p, n[k]); n[k] *= 2; } }
   }
   for (int k = 0; k < 200; k++) free(b[k]);
   return NULL;
}
int main(void)
{
   if (!(report = (int (*)(char *, size_t))dlsym(RTLD_DEFAULT, "heap_line"))) return 1;
   for (size_t n = 100; n < 1 << 20; n *= 3000) { char *volatile p = malloc(n); free(p); } /* the two arenas of this thread */
   look("start");
   blocks(64 * MiB, 4, 64.0625, 0, "4 of 64 MiB");
   blocks(32 * MiB, 8, 32.0625, 0, "8 of 32 MiB");
   blocks(4 * MiB, 32, 6, 1, "32 of 4 MiB");
   pthread_t t[6];
   for (size_t i = 0; i < 6; i++) pthread_create(&t[i], NULL, worker, (void *)(i + 1));
   for (size_t i = 0; i < 6; i++) pthread_join(t[i], NULL);
   look("6 threads");
   if (bad) return 1;
   puts("console heap: as expected");
}
