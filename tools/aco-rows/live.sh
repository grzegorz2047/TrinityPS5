#!/bin/bash
# SPDX-License-Identifier: MIT
# live.sh MESA BUILD WORK: how much memory and time do three changes to ACO's live sets save?
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); src=$(cd "$1" && pwd); build=$(cd "$2" && pwd); mkdir -p "$3"; work=$(cd "$3" && pwd)
so=src/amd/vulkan/libvulkan_radeon.so; shim=src/amd/drm-shim/libamdgpu_noop_drm_shim.so
make_so() { ninja -C "$build" $so $shim > "$work/$1.log" 2>&1 || { grep -A8 -E "error|FAILED" "$work/$1.log" | head -40; exit 1; }; cp "$build/$so" "$work/$1.so"; }
make_so base
patch -d "$src" -p1 -s < "$here/aco-postra-rows.patch"; make_so new
rm -rf "$work/keep"; cp -r "$src/src/amd/compiler" "$work/keep"
for v in ref cap early all; do
  cp "$work"/keep/aco_{util.h,interface.cpp} "$src/src/amd/compiler/"
  python3 "$here/live.py" apply "$src" $([ $v = all ] && echo ref cap early || echo $v); make_so $v
done
python3 "$here/gen.py" "$work/glsl"; mkdir -p "$work"/{spv,big,m,t,o}
ls "$work/glsl" | xargs -P"$(nproc)" -I{} sh -c "glslangValidator -V --target-env vulkan1.3 -o '$work/spv/{}.spv' '$work/glsl/{}' > /dev/null || exit 255"
ls "$work/glsl_big" | xargs -P"$(nproc)" -I{} sh -c "glslangValidator -V --target-env vulkan1.3 -o '$work/big/{}.spv' '$work/glsl_big/{}' > /dev/null || exit 255"
cp "$work"/spv/{quad.vert,a.rmiss,a.rchit}.spv "$work"/spv/c1*.spv "$work"/spv/c09[0-9]*.spv "$work/big/"
gcc -O1 -Wall -I "$src/include" "$here/compile.c" -ldl -o "$work/compile"; gcc -O2 -fPIC -shared "$here/meter.c" -ldl -lpthread -o "$work/meter.so"
run() { # VARIANT GPU SET OUT ERR PRELOAD
  mkdir -p "$4"; MESA_SHADER_CACHE_DISABLE=true AMDGPU_GPU_ID=$2 LD_PRELOAD="$6 $build/$shim" setarch -R "$work/compile" "$work/$1.so" "$work/$3" "$4" > /dev/null 2> "$5" || { echo "FAILED $1 $2 $3"; tail -n 3 "$5"; exit 1; }; }
export -f run; export work build shim
vs="base new ref cap early all"
for v in $vs; do for g in gfx1013 navi31 vega10; do echo "$v $g spv $work/o/$v/$g $work/o/$v.$g.err"; done; done | xargs -P"$(nproc)" -L1 bash -c 'run "$0" "$1" "$2" "$3" "$4" ""'
for v in $vs; do echo "$v gfx1013 big $work/o/$v/big $work/m/$v.big.err"; done | xargs -P2 -L1 bash -c 'run "$0" "$1" "$2" "$3" "$4" "$work/meter.so"'
for n in 1 2 3; do for v in $vs; do run $v gfx1013 big "$work/o/$v/big" "$work/t/$v.$n.err" ""; done; done   # one at a time
bad=0
for v in new ref cap early all; do for g in gfx1013 navi31 vega10 big; do diff -rq "$work/o/base/$g" "$work/o/$v/$g" > "$work/diff.txt" && echo "same code: $v $g ($(ls "$work/o/$v/$g" | wc -l))" || { echo "DIFFERENT $v $g: $(wc -l < "$work/diff.txt")"; bad=1; }; done; done
python3 "$here/live.py" table "$work"
exit $bad
