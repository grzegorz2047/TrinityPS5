#!/bin/bash
# SPDX-License-Identifier: MIT
# build.sh MESA BUILD DXIL_SPIRV KIT: all that run.sh needs, in the folder KIT.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); rows=$here/../aco-rows
src=$(cd "$1" && pwd); build=$(cd "$2" && pwd); spirv=$(cd "$3" && pwd); mkdir -p "$4/work"; kit=$(cd "$4" && pwd)
file=src/amd/compiler/aco_optimizer_postRA.cpp; so=src/amd/vulkan/libvulkan_radeon.so; shim=src/amd/drm-shim/libamdgpu_noop_drm_shim.so
variant() { # NAME
  ninja -C "$build" $so $shim > "$kit/work/$1.log" 2>&1 || { grep -A8 -E "error|FAILED" "$kit/work/$1.log" | head -40; exit 1; }
  strip --strip-debug -o "$kit/$1.so" "$build/$so"; echo "built $1"; }
cp "$src/$file" "$kit/work/base.cpp"; variant base
patch -d "$src" -p1 -s < "$rows/aco-postra-rows.patch"; cp "$src/$file" "$kit/work/new.cpp"; variant new
python3 "$rows/break.py" "$kit/work/new.cpp" "$kit/work"
for v in shadow shadow_first_pred no_merge old_nonsense; do cp "$kit/work/$v.cpp" "$src/$file"; variant $v; done
cp "$kit/work/new.cpp" "$src/$file"; patch -d "$src" -p1 -s < "$here/aco-idset-by-reference.patch"; variant next
pool() { g++ -std=c++20 -g -O1 -fsanitize=address,undefined -w -DHAVE_ENDIAN_H -DHAVE___BUILTIN_CLZ -DHAVE___BUILTIN_CLZLL -DHAVE___BUILTIN_FFS -DHAVE___BUILTIN_FFSLL -DHAVE___BUILTIN_POPCOUNT -DHAVE___BUILTIN_POPCOUNTLL -DHAVE___BUILTIN_UNREACHABLE -I "$src/src" -I "$src/include" -I "$src/src/amd/compiler" "$here/pool_test.cpp" -o "$kit/work/pool_test" || exit 1
  "$kit/work/pool_test"; }
if pool; then echo "the test of the pool does not notice the old growth"; exit 1; fi
patch -d "$src" -p1 -s < "$here/aco-pool-growth.patch"; pool; variant pool
# Walks from loop header phis in nir_range_analysis.c without a hash set each. The answers stay the same, also in very long walks:
# the tests pass with the old code, and notice two faults that lose sources of long walks.
phi=src/compiler/nir/nir_range_analysis.c; search=src/compiler/nir/nir_search.c
nir_build() { ninja -C "$build" src/compiler/nir/nir_tests > "$kit/work/nir_tests.log" 2>&1 || { grep -A8 -E "error|FAILED" "$kit/work/nir_tests.log" | head -40; exit 1; }; }
nir_tests() { timeout 300 "$build/src/compiler/nir/nir_tests" --gtest_brief=1 "$@"; }
edit() { # FILE OLD NEW
  python3 - "$@" <<'P'
import sys
p, a, b = sys.argv[1:]; t = open(p, encoding="utf-8").read(); assert t.count(a) == 1, (t.count(a), a); open(p, "w", encoding="utf-8").write(t.replace(a, b))
P
}
cp "$src/$phi" "$kit/work/phi_old.c"; cp "$src/$search" "$kit/work/search.c"
patch -d "$src" -p1 -s < "$here/nir-phi-walk-marks-test.patch"; nir_build; echo "old walks:"; nir_tests | tail -2
patch -d "$src" -p1 -s < "$here/nir-phi-walk-marks.patch"; cp "$src/$phi" "$kit/work/phi.c"; nir_build; echo "new walks:"; nir_tests | tail -2; variant marks
fault() { edit "$src/$phi" "$1" "$2"; nir_build; if nir_tests --gtest_filter='*phi_walk*' > "$kit/work/fault.txt" 2>&1; then echo "the tests do not notice: $2"; exit 1; fi
  echo "noticed: $2: $(grep -cE "^\[  FAILED  \] .*phi_walk.*\(" "$kit/work/fault.txt") tests"; cp "$kit/work/phi.c" "$src/$phi"; }
fault "return !found;" "return false;"; fault "if (visited->slots[slot] == def)" "if (true)"
# The old way beside the new one at every step; it stops the compiler when they differ. meter.so counts the walks.
edit "$src/$phi" "/* Returns whether the def is new to this walk. */
static bool
visit_def(" "static bool
visit_def_new("
edit "$src/$phi" "   struct set *others;
};
" "   struct set *others, *old;
};
#include <stdio.h>
#include <stdlib.h>
extern __attribute__((weak, visibility(\"default\"))) void meter_walk(int kind, unsigned visited, int in_set);
"
edit "$src/$phi" "/* recursively gather at most \"buf_size\" phi/bcsel sources */" "static bool
visit_def(struct visited_defs *visited, nir_def *def)
{
   const bool is_new = !_mesa_set_search(visited->old, def);
   _mesa_set_add(visited->old, def);
   if (visit_def_new(visited, def) != is_new) {
      fprintf(stderr, \"WALKS DIFFER\\n\");
      abort();
   }
   return is_new;
}

/* recursively gather at most \"buf_size\" phi/bcsel sources */"
edit "$src/$phi" "struct visited_defs visited = {0};" "struct visited_defs visited = {0};
      visited.old = _mesa_pointer_set_create(NULL);"
edit "$src/$phi" "      _mesa_set_destroy(visited.others, NULL);" "      if (meter_walk)
         meter_walk(safe_value != 0, visited.old->entries, visited.others != NULL);
      _mesa_set_destroy(visited.old, NULL);
      _mesa_set_destroy(visited.others, NULL);"
edit "$src/$search" "static bool
nir_algebraic_instr(" "extern __attribute__((weak, visibility(\"default\"))) void meter_clear(void);
static bool
nir_algebraic_instr("
edit "$src/$search" "         if (state->numlsb_ht->entries)
" "         if (state->numlsb_ht->entries && meter_clear) meter_clear();
         if (state->numlsb_ht->entries)
"
nir_build; echo "both walks:"; nir_tests | tail -2; variant checked; cp "$kit/work/phi_old.c" "$src/$phi"; cp "$kit/work/search.c" "$src/$search"
# Mesa's correction of the same walk, of 2026-12-01: two components of one vector are two values.
patch -d "$src" -p1 -s < "$here/mesa/2f052e90.patch"; variant component; patch -d "$src" -R -p1 -s < "$here/mesa/2f052e90.patch"
# Two fixes from Mesa itself, of 2026-11-16, for a pass that takes minutes for some shaders.
for p in 8159fedf f55dc332; do patch -d "$src" -p1 -s < "$here/mesa/$p.patch"; done; variant vars
cp "$kit/work/phi.c" "$src/$phi"; variant all; cp "$kit/work/phi_old.c" "$src/$phi" # both
# A third one, of 2026-11-08, corrects what the pass makes: here the code may differ.
cp "$src/src/compiler/nir/nir_opt_copy_prop_vars.c" "$kit/work/vars.c"; patch -d "$src" -p1 -s < "$here/mesa/17e0d46b.patch"; variant ssafix
cp "$kit/work/vars.c" "$src/src/compiler/nir/nir_opt_copy_prop_vars.c"
# The same with a limit that can be set, in bytes, to find the best one.
sed -i 's|static constexpr size_t maximum_growth = .*;|static inline const size_t maximum_growth = getenv("ACO_POOL_MAX") ? strtoull(getenv("ACO_POOL_MAX"), nullptr, 10) : SIZE_MAX / 4;|; s|^#include <cassert>|&\n#include <cstdint>\n#include <cstdlib>|' "$src/src/amd/compiler/aco_util.h"
grep -q ACO_POOL_MAX "$src/src/amd/compiler/aco_util.h"; variant limit
for p in "base new" "new next" "base next" "next pool" "pool vars" "vars ssafix" "pool marks" "marks checked" "pool component" "vars all" "marks all"; do read -r a b <<< "$p"; if cmp -s "$kit/$a.so" "$kit/$b.so"; then echo "$a and $b are one driver"; exit 1; fi; done
strip --strip-debug -o "$kit/shim.so" "$build/$shim"
if ldd "$kit/new.so" "$kit/shim.so" | grep -E "LLVM|not found"; then echo "the driver needs more than a plain system has"; exit 1; fi

# Samplers from the global heap get the set of the other samplers, not the one of the textures.
python3 - "$spirv/dxil_spirv.cpp" <<'P'
import pathlib, sys
p = pathlib.Path(sys.argv[1]); t = p.read_text()
at = t.index("static dxil_spv_bool remap_sampler("); old = "vk_binding->set = 0;"
at = t.index(old, at); assert at < t.index("else if (remapper->bindless)", t.index("static dxil_spv_bool remap_sampler("))
p.write_text(t[:at] + "vk_binding->set = 2;" + t[at + len(old):])
P
cmake -S "$spirv" -B "$spirv/build" -G Ninja -DCMAKE_BUILD_TYPE=Release > "$kit/work/cmake.log"
ninja -C "$spirv/build" dxil-spirv > "$kit/work/spirv.log" || { tail -30 "$kit/work/spirv.log"; exit 1; }
strip -o "$kit/dxil-spirv" "$spirv/build/dxil-spirv"
mkdir -p "$kit/lib"; cp -L "$spirv"/build/libdxil-spirv-c-shared.so.2 "$kit/lib/"
gcc -O1 -Wall -Werror -Wno-missing-braces -I "$src/include" "$here/real.c" -ldl -lpthread -o "$kit/real"
gcc -O2 -fPIC -shared "$here/meter.c" -ldl -lpthread -o "$kit/meter.so"
mkdir -p "$kit/tools"; cp -r "$here" "$rows" "$kit/tools/"; ldd "$kit/dxil-spirv" "$kit/real" "$kit/new.so"
