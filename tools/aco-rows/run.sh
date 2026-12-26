#!/bin/bash
# SPDX-License-Identifier: MIT
# run.sh MESA_SOURCE BUILD_DIR WORK_DIR: build RADV as it is, with the patch, and with the patch
# broken on purpose; make the same shaders with each, and compare the results byte for byte.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); src=$(cd "$1" && pwd); build=$(cd "$2" && pwd); mkdir -p "$3"; work=$(cd "$3" && pwd)
file=src/amd/compiler/aco_optimizer_postRA.cpp; so=src/amd/vulkan/libvulkan_radeon.so; shim=src/amd/drm-shim/libamdgpu_noop_drm_shim.so
gpus=${GPUS:-"gfx1013 navi10 navi21 navi31 vega10 polaris10"}
cp "$src/$file" "$work/base.cpp"

variant() { # NAME SOURCE: build the driver with this source and keep it
  cp "$2" "$src/$file"; ninja -C "$build" $so $shim > "$work/$1.log" 2>&1 || { grep -A8 -E "error|FAILED" "$work/$1.log" | head -40; exit 1; }
  cp "$build/$so" "$work/$1.so"; }
variant base "$work/base.cpp"
patch -d "$src" -p1 -s < "$here/aco-postra-rows.patch"; cp "$src/$file" "$work/new.cpp"
variant new "$work/new.cpp"
python3 "$here/break.py" "$work/new.cpp" "$work"
for v in rows nonsense old_nonsense no_logical no_linear one_early first_pred no_merge loop_header; do variant $v "$work/$v.cpp"; done
cp "$work/new.cpp" "$src/$file"

python3 "$here/gen.py" "$work/glsl"; mkdir -p "$work/spv" "$work/spv_big"
ls "$work/glsl_big" | xargs -P"$(nproc)" -I{} sh -c "glslangValidator -V --target-env vulkan1.3 -o '$work/spv_big/{}.spv' '$work/glsl_big/{}' > /dev/null || exit 255"
ls "$work/glsl" | xargs -P"$(nproc)" -I{} sh -c "glslangValidator -V --target-env vulkan1.3 -o '$work/spv/{}.spv' '$work/glsl/{}' > '$work/spv/{}.log' || { cat '$work/spv/{}.log'; exit 255; }"
gcc -O1 -Wall -I "$src/include" "$here/compile.c" -ldl -o "$work/compile"
gcc -O2 -fPIC -shared "$here/meter.c" -ldl -lpthread -o "$work/meter.so"
cp "$work/spv/"{quad.vert,a.rmiss,a.rchit}.spv "$work/spv_big/"
# setarch -R: the driver stores a structure with four bytes of padding that hold a part of a stack
# address. Without random addresses they are the same in each process, and every byte can count.
make() { # VARIANT GPU OUT
  set=spv; case $3 in big_*) set=spv_big;; esac
  mkdir -p "$work/out/$3/$2"
  pre="$build/$shim"; case $3 in *meter_*) pre="$work/meter.so $pre";; esac
  MESA_SHADER_CACHE_DISABLE=true AMDGPU_GPU_ID=$2 LD_PRELOAD="$pre" timeout 1500 setarch -R "$work/compile" "$work/$1.so" "$work/$set" "$work/out/$3/$2" > "$work/out/$3/$2.txt" 2> "$work/out/$3/$2.err"; }
export -f make; export work build shim
jobs=(); for g in $gpus; do jobs+=("base $g base" "new $g new"); done
jobs+=("base gfx1013 meter_base" "new gfx1013 meter_new" "base gfx1013 big_meter_base" "new gfx1013 big_meter_new" "base gfx1013 again" "rows gfx1013 rows" "rows navi31 rows" "nonsense gfx1013 nonsense" "nonsense vega10 nonsense" "old_nonsense gfx1013 old_nonsense"); for v in no_logical no_linear one_early first_pred no_merge loop_header; do jobs+=("$v gfx1013 $v"); done
mkdir -p "$work/out"; printf '%s\n' "${jobs[@]}" | xargs -P"$(nproc)" -L1 bash -c 'make "$0" "$1" "$2" || echo "$0 $1: exit $?" > "$work/out/$2/$1.failed"'

bad=0; o="$work/out"
for g in $gpus; do
  if [ -e "$o/base/$g.failed" ] || [ -e "$o/new/$g.failed" ]; then echo "FAIL $g did not run"; tail -n 3 "$o/base/$g.err"; tail -n 3 "$o/new/$g.err"; bad=1; continue; fi
  n=$(ls "$o/base/$g" | wc -l); size=$(du -sb "$o/base/$g" | cut -f1)
  if diff -rq "$o/base/$g" "$o/new/$g" > "$work/diff.txt"; then echo "same      $g: $n of $n files, $size bytes. $(cat "$o/new/$g.txt")"; else echo "DIFFERENT $g: $(wc -l < "$work/diff.txt") of $n"; head -5 "$work/diff.txt"; bad=1; fi
done
diff -rq "$o/base/gfx1013" "$o/again/gfx1013" > /dev/null && echo "same      the old driver twice" || { echo "DIFFERENT the old driver twice: the comparison means nothing"; bad=1; }
for g in gfx1013 vega10; do diff -rq "$o/new/$g" "$o/nonsense/$g" > "$work/diff.txt" && echo "same      nonsense in new arrays, $g" || { echo "DIFFERENT nonsense in new arrays, $g"; bad=1; }; done
echo "for information: the old driver with nonsense in its arrays: $( (diff -rq "$o/base/gfx1013" "$o/old_nonsense/gfx1013" || true) | wc -l) files differ"
for v in no_logical no_linear one_early first_pred no_merge loop_header; do
  if [ -e "$o/$v/gfx1013.failed" ]; then echo "noticed   $v: $(cat "$o/$v/gfx1013.failed") $(grep -am1 -i assert "$o/$v/gfx1013.err" | cut -c1-160)"
  elif diff -rq "$o/base/gfx1013" "$o/$v/gfx1013" > "$work/diff.txt"; then echo "NOT NOTICED $v"; [ $v = loop_header ] || bad=1
  else echo "noticed   $v: $(wc -l < "$work/diff.txt") files differ"; fi
done
diff -rq "$o/base/gfx1013" "$o/rows/gfx1013" > /dev/null || { echo "DIFFERENT the driver that counts"; bad=1; }
for g in gfx1013 navi31; do echo "arrays, $g:"; python3 "$here/break.py" --table "$o/rows/$g.err"; done
echo "largest blocks, gfx1013:"; python3 "$here/blocks.py" "$work" gfx1013 meter || bad=1
echo "largest blocks, very large shaders:"; ls -l "$work/spv_big" | awk '/c9/{print "  "$NF" "$5" bytes of SPIR-V"}'; python3 "$here/blocks.py" "$work" gfx1013 big_meter || bad=1
exit $bad
