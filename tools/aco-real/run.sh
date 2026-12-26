#!/bin/bash
# SPDX-License-Identifier: MIT
# run.sh KIT DXIL WORK [COUNT EXTRA]: compile the shaders of the folder DXIL with each driver of KIT and compare.
# JOBS: how many at once (2). WORK must be new. Nothing leaves this computer.
set -euo pipefail
kit=$(cd "$1" && pwd); dxil=$(cd "$2" && pwd); mkdir "$3"; work=$(cd "$3" && pwd); count=${4:-1000}; extra=${5:-20}; jobs=${JOBS:-2}
tools=$kit/tools/aco-real; mkdir "$work/spv"; export kit dxil work
trap 'kill $(jobs -p) 2> /dev/null || true' EXIT; trap 'exit 130' INT TERM HUP
translate() { # with the options that vkd3d-proton uses for this driver, as far as the tool has them
  ulimit -d 2000000; LD_LIBRARY_PATH="$kit/lib" timeout "${2:-60}" "$kit/dxil-spirv" "$dxil/$1" --output "$work/spv/$1.tmp" --bindless --ssbo-uav --ssbo-srv --ssbo-rtas --uav-counter-force-ssbo \
    --enable-shader-demote --enable-shader-i8-dot --typed-uav-read-without-format --min-precision-native-16bit > /dev/null 2> "$work/spv/$1.err" \
    && mv "$work/spv/$1.tmp" "$work/spv/$1.spv" && rm "$work/spv/$1.err" || echo "$1" >> "$work/untranslated"; }
export -f translate; touch "$work/untranslated"
ls "$dxil" | xargs -P"$jobs" -I{} bash -c 'translate "$1"' _ {}
xargs -a "$work/untranslated" -I{} stat -c '%s %n' "$dxil/{}" | sort -rn | head -3 | awk '{print "  not translated, largest: " $1 " bytes"}'
[ -n "$(ls "$work/spv" | grep "spv$" | head -1)" ] || { echo "nothing was translated:"; cat "$work"/spv/*.err | sort | uniq -c | sort -rn | head -3; exit 1; }
echo "translated $(ls "$work/spv" | grep -c 'spv$') of $(ls "$dxil" | wc -l), not translated $(wc -l < "$work/untranslated")"
python3 -I "$tools/dxil.py" pick "$dxil" "$work/spv" "$count" "$extra" > "$work/picked"
# Dealt out in turn by size. Every second part is turned round, so that not all large ones run at once.
(cd "$work/spv" && sed 's/$/.spv/' "$work/picked" | xargs ls -S) | sed 's/\.spv$//' | awk -v n="$jobs" -v w="$work" '{print > (w "/part" NR % n)}'
for i in $(seq 1 2 $((jobs - 1))); do tac "$work/part$i" > "$work/turned"; mv "$work/turned" "$work/part$i"; done
make() { # DRIVER OUT SETTINGS
  local pids=() ok=0; mkdir "$work/$2"
  for p in "$work"/part*; do
    env MESA_SHADER_CACHE_DISABLE=true AMDGPU_GPU_ID=gfx1013 RADV_PERFTEST="${3:-}" LD_PRELOAD="$kit/meter.so $kit/shim.so" \
      setarch -R "$kit/real" "$kit/$1.so" "$work/spv" "$work/$2" < "$p" > "$work/$2/${p##*/}.log" 2> "$work/$2/${p##*/}.err" & pids+=($!)
  done
  for p in "${pids[@]}"; do wait "$p" || ok=1; done
  [ $ok = 0 ] || { echo "FAILED $1"; tail -n 3 "$work/$2"/*.err; exit 1; }; }
bad=0
compare() { python3 "$tools/compare.py" "$work" "$@" || { bad=1; echo "  ^ NOT AS EXPECTED"; }; }
arrays() { cat "$work/$1"/*.err | awk -v r="$1" '/^shadow: .* are the same/{n+=$2; s++} /shadow: block .* differs/{d++} END{printf "%s: %d arrays in %d shaders are the same, %d shaders differ\n", r, n, s, d}'; }
make base base; make new new; make new new2; make base base2 # in this order, so that a drift in speed shows
compare base new; echo "each driver twice, to see how exact the times are:"; compare base base2; compare new new2
make next next; compare base next
make shadow shadow; compare base shadow; arrays shadow; ! grep -hq "shadow: block" "$work"/shadow/*.err || bad=1; grep -hq "are the same" "$work"/shadow/*.err || bad=1
for v in base new; do make $v ${v}32 cswave32,pswave32,gewave32; done; compare base32 new32; compare base base32 --expect-difference
make old_nonsense old_nonsense; echo "for information, does the old driver read values that it never wrote:"; compare base old_nonsense --information
echo "== faults on purpose:"
make shadow_first_pred fault_arrays; arrays fault_arrays; grep -hq "shadow: block" "$work"/fault_arrays/*.err || { echo "NOT NOTICED"; bad=1; }
make no_merge fault_code; compare base fault_code --expect-one
head -1 "$work/base/part0.err"; echo "$(wc -l < "$work/picked") shaders picked, $(wc -l < "$work/untranslated") not translated"; [ $bad = 0 ] && echo "as expected"; exit $bad
