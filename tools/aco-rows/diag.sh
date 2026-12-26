#!/bin/bash
# diag.sh MESA BUILD WORK: one driver, many runs: which bytes change?
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); src=$(cd "$1" && pwd); build=$(cd "$2" && pwd); mkdir -p "$3/spv" "$3/glsl"; work=$(cd "$3" && pwd)
so=src/amd/vulkan/libvulkan_radeon.so; shim=src/amd/drm-shim/libamdgpu_noop_drm_shim.so
ninja -C "$build" $so $shim > "$work/build.log" 2>&1 || { tail -30 "$work/build.log"; exit 1; }
python3 "$here/gen.py" "$work/glsl"
for f in c000_1.comp c004_8.comp c007_30.comp f000_1.frag r000_1.rgen quad.vert a.rmiss a.rchit; do glslangValidator -V --target-env vulkan1.3 -o "$work/spv/$f.spv" "$work/glsl/$f" > /dev/null; done
gcc -O1 -I "$src/include" "$here/compile.c" -ldl -o "$work/compile"
for g in gfx1013 vega10; do
  for n in a1 a2 a3 a4 a5 a6 n1 n2 n3 n4; do
    mkdir -p "$work/bin/$g/$n"; pre=(); [[ $n == n* ]] && pre=(setarch -R)
    MESA_SHADER_CACHE_DISABLE=true AMDGPU_GPU_ID=$g LD_PRELOAD="$build/$shim" "${pre[@]}" "$work/compile" "$build/$so" "$work/spv" "$work/bin/$g/$n" > /dev/null 2>&1 || echo "$g $n failed"
    echo "$g $n $(cat "$work/bin/$g/$n"/* | sha256sum | cut -c1-12)"
  done
  for f in c000_1.comp f000_1.frag; do for n in a2 a3 a4 n1; do echo "$g $f a1 against $n"; python3 "$here/cachefile.py" "$work/bin/$g/a1/$f.spv.bin" "$work/bin/$g/$n/$f.spv.bin"; done; done
done
