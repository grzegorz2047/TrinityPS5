#!/bin/bash
# SPDX-License-Identifier: MIT
# run.sh KIT DXIL WORK [COUNT EXTRA]: compile the shaders of the folder DXIL with each driver of KIT and compare.
# JOBS: how many at once (2). NAMED: shaders that must be among them. Nothing leaves this computer.
# WORK is new, or one of an earlier run with the same KIT and DXIL that was stopped: what is complete there is used again.
# SHORT=1: only the drivers without the patches, with the first and with the second as well, once each. SHORT="A B C": these; A is compared with the others.
set -euo pipefail
kit=$(cd "$1" && pwd); dxil=$(cd "$2" && pwd); mkdir -p "$3"; work=$(cd "$3" && pwd); count=${4:-1000}; extra=${5:-20}; jobs=${JOBS:-2}
tools=$kit/tools/aco-real; export kit dxil work
trap 'kill $(jobs -p) 2> /dev/null || true' EXIT; trap 'exit 130' INT TERM HUP
if [ ! -e "$work/ready" ]; then
rm -rf "${work:?}"/*
python3 -I "$tools/dxil.py" translate "$kit" "$dxil" "$work" "$jobs"
python3 -I "$tools/dxil.py" pick "$dxil" "$work" "$count" "$extra" ${NAMED:-} > "$work/picked"
python3 -I "$tools/dxil.py" translate "$kit" "$dxil" "$work" "$jobs" "$work/picked"
touch "$work/ready"
fi
rm -f "$work"/part*
# Dealt out in turn by size. Every second part is turned round, so that not all large ones run at once.
(cd "$work/spv" && sed 's/$/.spv/' "$work/picked" | xargs ls -S) | sed 's/\.spv$//' | awk -v n="$jobs" -v w="$work" '{print > (w "/part" NR % n)}'
for i in $(seq 1 2 $((jobs - 1))); do tac "$work/part$i" > "$work/turned"; mv "$work/turned" "$work/part$i"; done
make() { # DRIVER OUT SETTINGS
  local pids=() ok=0; [ ! -e "$work/$2/complete" ] || return 0; rm -rf "${work:?}/$2"; mkdir "$work/$2"
  for p in "$work"/part*; do
    env MESA_SHADER_CACHE_DISABLE=true AMDGPU_GPU_ID=gfx1013 RADV_PERFTEST="${3:-}" LD_PRELOAD="$kit/meter.so $kit/shim.so" \
      setarch -R "$kit/real" "$kit/$1.so" "$work/spv" "$work/$2" < "$p" > "$work/$2/${p##*/}.log" 2> "$work/$2/${p##*/}.err" & pids+=($!)
  done
  for p in "${pids[@]}"; do wait "$p" || ok=1; done
  [ $ok = 0 ] || { echo "FAILED $1"; tail -n 3 "$work/$2"/*.err; exit 1; }; touch "$work/$2/complete"; }
bad=0
compare() { python3 "$tools/compare.py" "$work" "$@" || { bad=1; echo "  ^ NOT AS EXPECTED"; }; }
arrays() { cat "$work/$1"/*.err | awk -v r="$1" '/^shadow: .* are the same/{n+=$2; s++} /shadow: block .* differs/{d++} END{printf "%s: %d arrays in %d shaders are the same, %d shaders differ\n", r, n, s, d}'; }
if [ -n "${SHORT:-}" ]; then
  [ "$SHORT" != 1 ] || SHORT="base new next"
  read -r first others <<< "$SHORT"; make "$first" "$first"; for v in $others; do make "$v" "$v"; compare "$first" "$v"; done; exit $bad
fi
make base base; make new new; make new new2; make base base2 # in this order, so that a drift in speed shows
compare base new; echo "each driver twice, to see how exact the times are:"; compare base base2; compare new new2
make next next; compare base next; make pool pool; compare base pool; compare next pool; make vars vars; compare pool vars
make marks marks; compare pool marks; make checked checked; compare pool checked; python3 "$tools/walks.py" "$work/checked"
make shadow shadow; compare base shadow; arrays shadow; ! grep -hq "shadow: block" "$work"/shadow/*.err || bad=1; grep -hq "are the same" "$work"/shadow/*.err || bad=1
for v in base new; do make $v ${v}32 cswave32,pswave32,gewave32; done; compare base32 new32; compare base base32 --expect-difference
make old_nonsense old_nonsense; echo "for information, does the old driver read values that it never wrote:"; compare base old_nonsense --information
echo "== faults on purpose:"
make shadow_first_pred fault_arrays; arrays fault_arrays; grep -hq "shadow: block" "$work"/fault_arrays/*.err || { echo "NOT NOTICED"; bad=1; }
make no_merge fault_code; compare base fault_code --expect-one
head -1 "$work/base/part0.err"; echo "$(wc -l < "$work/picked") shaders picked, $(wc -l < "$work/untranslated") not translated"; [ $bad = 0 ] && echo "as expected"; exit $bad
