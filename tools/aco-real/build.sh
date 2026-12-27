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
# Two fixes from Mesa itself, of 2026-11-16, for a pass that takes minutes for some shaders.
for p in 8159fedf f55dc332; do patch -d "$src" -p1 -s < "$here/mesa/$p.patch"; done; variant vars
# A third one, of 2026-11-08, corrects what the pass makes: here the code may differ.
cp "$src/src/compiler/nir/nir_opt_copy_prop_vars.c" "$kit/work/vars.c"; patch -d "$src" -p1 -s < "$here/mesa/17e0d46b.patch"; variant ssafix
cp "$kit/work/vars.c" "$src/src/compiler/nir/nir_opt_copy_prop_vars.c"
# The same with a limit that can be set, in bytes, to find the best one.
sed -i 's|static constexpr size_t maximum_growth = .*;|static inline const size_t maximum_growth = getenv("ACO_POOL_MAX") ? strtoull(getenv("ACO_POOL_MAX"), nullptr, 10) : SIZE_MAX / 4;|; s|^#include <cassert>|&\n#include <cstdint>\n#include <cstdlib>|' "$src/src/amd/compiler/aco_util.h"
grep -q ACO_POOL_MAX "$src/src/amd/compiler/aco_util.h"; variant limit
for p in "base new" "new next" "base next" "next pool" "pool vars" "vars ssafix"; do read -r a b <<< "$p"; if cmp -s "$kit/$a.so" "$kit/$b.so"; then echo "$a and $b are one driver"; exit 1; fi; done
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
