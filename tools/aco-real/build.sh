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
# A limit for the walks from loop header phis in nir_range_analysis.c. Its tests have to notice when it is missing.
phi=src/compiler/nir/nir_range_analysis.c; search=src/compiler/nir/nir_search.c
nir_build() { ninja -C "$build" src/compiler/nir/nir_tests > "$kit/work/nir_tests.log" 2>&1 || { grep -A8 -E "error|FAILED" "$kit/work/nir_tests.log" | head -40; exit 1; }; }
nir_tests() { "$build/src/compiler/nir/nir_tests" --gtest_brief=1 "$@"; }
patch -d "$src" -p1 -s < "$here/nir-phi-walk-limit-test.patch"; nir_build
if nir_tests --gtest_filter='*phi_walk*' > "$kit/work/phi_before.txt" 2>&1; then echo "the tests do not notice the missing limit"; exit 1; fi
grep -E "FAILED" "$kit/work/phi_before.txt" | sort -u; if grep -q "FAILED.*longest_phi_walk" "$kit/work/phi_before.txt"; then echo "the longest walk fails without the limit"; exit 1; fi
patch -d "$src" -p1 -s < "$here/nir-phi-walk-limit.patch"; nir_build; nir_tests | tail -3; variant phis
# The same with a limit from PHI_WALK (default: none), and with the walks counted by meter.so.
cp "$src/$phi" "$kit/work/phi.c"; cp "$src/$search" "$kit/work/search.c"
python3 - "$src/$phi" "$src/$search" <<'P'
import sys
def ed(p, rs):
    t = open(p).read()
    for a, b in rs:
        assert t.count(a) == 1, a; t = t.replace(a, b)
    open(p, "w").write(t)
ed(sys.argv[1], [("#define MAX_PHI_WALK 1024\n", """#include <stdlib.h>
static unsigned max_phi_walk = 1u << 31;
#define MAX_PHI_WALK max_phi_walk
__attribute__((constructor)) static void read_max(void) { const char *s = getenv("PHI_WALK"); if (s) max_phi_walk = strtoul(s, NULL, 10); }
extern __attribute__((weak, visibility("default"))) void meter_walk(int kind, unsigned visited, int cut);
"""), ("      _mesa_set_destroy(visited, NULL);\n", "      if (meter_walk) meter_walk(safe_value != 0, visited->entries, cut);\n      _mesa_set_destroy(visited, NULL);\n")])
ed(sys.argv[2], [("static bool\nnir_algebraic_instr(", """extern __attribute__((weak, visibility("default"))) void meter_clear(void);
static bool\nnir_algebraic_instr("""), ("         if (state->numlsb_ht->entries)\n", "         if (state->numlsb_ht->entries && meter_clear) meter_clear();\n         if (state->numlsb_ht->entries)\n")])
P
variant walks; cp "$kit/work/phi.c" "$src/$phi"; cp "$kit/work/search.c" "$src/$search"; patch -d "$src" -R -p1 -s < "$here/nir-phi-walk-limit.patch"
# Mesa's correction of the same walk, of 2026-12-01: two components of one vector are two values.
patch -d "$src" -p1 -s < "$here/mesa/2f052e90.patch"; variant component; patch -d "$src" -R -p1 -s < "$here/mesa/2f052e90.patch"
# Two fixes from Mesa itself, of 2026-11-16, for a pass that takes minutes for some shaders.
for p in 8159fedf f55dc332; do patch -d "$src" -p1 -s < "$here/mesa/$p.patch"; done; variant vars
patch -d "$src" -p1 -s < "$here/nir-phi-walk-limit.patch"; variant all; patch -d "$src" -R -p1 -s < "$here/nir-phi-walk-limit.patch" # both
# A third one, of 2026-11-08, corrects what the pass makes: here the code may differ.
cp "$src/src/compiler/nir/nir_opt_copy_prop_vars.c" "$kit/work/vars.c"; patch -d "$src" -p1 -s < "$here/mesa/17e0d46b.patch"; variant ssafix
cp "$kit/work/vars.c" "$src/src/compiler/nir/nir_opt_copy_prop_vars.c"
# The same with a limit that can be set, in bytes, to find the best one.
sed -i 's|static constexpr size_t maximum_growth = .*;|static inline const size_t maximum_growth = getenv("ACO_POOL_MAX") ? strtoull(getenv("ACO_POOL_MAX"), nullptr, 10) : SIZE_MAX / 4;|; s|^#include <cassert>|&\n#include <cstdint>\n#include <cstdlib>|' "$src/src/amd/compiler/aco_util.h"
grep -q ACO_POOL_MAX "$src/src/amd/compiler/aco_util.h"; variant limit
for p in "base new" "new next" "base next" "next pool" "pool vars" "vars ssafix" "pool phis" "phis walks" "pool component" "vars all" "phis all"; do read -r a b <<< "$p"; if cmp -s "$kit/$a.so" "$kit/$b.so"; then echo "$a and $b are one driver"; exit 1; fi; done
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
