#!/bin/bash
# SPDX-License-Identifier: MIT
# o2.sh MESA BUILD WORK: which bytes differ between two runs of one driver, and between old and new?
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); src=$(cd "$1" && pwd); build=$(cd "$2" && pwd); mkdir -p "$3"; work=$(cd "$3" && pwd)
so=src/amd/vulkan/libvulkan_radeon.so; shim=src/amd/drm-shim/libamdgpu_noop_drm_shim.so
make_so() { ninja -C "$build" $so $shim > "$work/$1.log" 2>&1 || { tail -30 "$work/$1.log"; exit 1; }; cp "$build/$so" "$work/$1.so"; }
make_so base; patch -d "$src" -p1 -s < "$here/aco-postra-rows.patch"; make_so new
python3 "$here/live.py" apply "$src" ref; make_so ref
python3 "$here/gen.py" "$work/glsl"; mkdir -p "$work/spv"
ls "$work/glsl" | xargs -P"$(nproc)" -I{} sh -c "glslangValidator -V --target-env vulkan1.3 -o '$work/spv/{}.spv' '$work/glsl/{}' > /dev/null || exit 255"
ls "$work/glsl_big" | xargs -P"$(nproc)" -I{} sh -c "glslangValidator -V --target-env vulkan1.3 -o '$work/spv/{}.spv' '$work/glsl_big/{}' > /dev/null || exit 255"
gcc -O1 -I "$src/include" "$here/compile.c" -ldl -o "$work/compile"
run() { mkdir -p "$work/o/$3/$2"; MESA_SHADER_CACHE_DISABLE=true AMDGPU_GPU_ID=$2 LD_PRELOAD="$build/$shim" setarch -R "$work/compile" "$work/$1.so" "$work/spv" "$work/o/$3/$2" > /dev/null 2> "$work/o/$3/$2.err" || { echo "FAILED $1 $2"; exit 1; }; }
export -f run; export work build shim
for g in gfx1013 navi10 navi21 navi31 vega10 polaris10; do for v in base:b1 new:n1 ref:r1 ref:r2; do echo "${v%:*} $g ${v#*:}"; done; done | xargs -P"$(nproc)" -L1 bash -c 'run "$0" "$1" "$2"'
python3 "$here/o2.py" "$work/o"
