/* SPDX-License-Identifier: MIT
 * The memory pool of ACO: every piece keeps what was written to it, has its alignment, and little is asked for in vain.
 * Built against the aco_util.h of a Mesa tree. */
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <random>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <vector>

static std::unordered_map<void*, size_t> blocks;
static size_t held, most;
static void* counted_malloc(size_t n) { void* p = malloc(n); blocks[p] = n; held += n; most = std::max(most, held); return p; }
static void counted_free(void* p) { if (p) { held -= blocks.at(p); blocks.erase(p); } free(p); }
#include "util/bitscan.h"
#include "util/macros.h"
#include "util/u_math.h"
#define malloc counted_malloc
#define free counted_free
#include "aco_util.h"
#undef malloc
#undef free

struct Piece { uint8_t* p; size_t n; uint8_t v; };
static int bad;
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); bad = 1; } } while (0)

int main()
{
   const size_t MiB = 1 << 20, spare = 9 * MiB;
   std::mt19937 rng(1);
   for (int round = 0; round < 60; round++) {
      {
         aco::monotonic_buffer_resource m(round % 3 ? 4096 : round % 2 ? 65536 : 1);
         for (int life = 0; life < 4; life++) {
            std::vector<Piece> pieces;
            size_t used = 0, large = 0;
            const size_t want = (size_t[]){1000, 3 * MiB, 40 * MiB, 90 * MiB}[(round + life) % 4];
            while (used < want) {
               const unsigned kind = rng() % 1000;
               size_t n = kind < 900 ? rng() % 200 : kind < 997 ? rng() % 60000 : kind < 999 ? rng() % (3 * MiB) : 4 * MiB - 40 + rng() % 80;
               if (rng() % 20000 == 0) n = 12 * MiB;
               const size_t alignment = (size_t)1 << rng() % 4;
               uint8_t* p = (uint8_t*)m.allocate(n, alignment);
               CHECK((uintptr_t)p % alignment == 0);
               pieces.push_back({p, n, (uint8_t)rng()});
               memset(p, pieces.back().v, n);
               used += n;
               if (n > MiB) large += 4 * MiB; /* what a large piece can leave empty before it */
            }
            for (const Piece& x : pieces) CHECK(std::all_of(x.p, x.p + x.n, [&](uint8_t b) { return b == x.v; }));
            CHECK(held <= used + used / 4 + large + spare);
            if (life % 2) m.release(); else m.release_reallocate();
            CHECK(held <= std::max(13 * MiB, (size_t)65536));
         }
         aco::monotonic_buffer_resource other(std::move(m));
         memset(other.allocate(5 * MiB, 8), 1, 5 * MiB);
         m = std::move(other);
      }
      CHECK(held == 0 && blocks.empty());
      if (bad) return 1;
   }
   printf("pool: as expected, most held %zu MiB\n", most / MiB);
}
