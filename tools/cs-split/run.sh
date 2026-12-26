#!/bin/bash
# SPDX-License-Identifier: MIT
# run.sh MESA BUILD WORK: the tests of log.patch and split.patch on the PC model of the PS5 driver.
set -uo pipefail
here=$(cd "$(dirname "$0")" && pwd); src=$(cd "$1" && pwd); build=$(cd "$2" && pwd); mkdir -p "$3/spv"; work=$(cd "$3" && pwd)
export MESA_SHADER_CACHE_DISABLE=true
so=src/amd/vulkan/libvulkan_radeon.so
make_so() { ninja -k 0 -C "$build" $so > "$work/$1.log" 2>&1 || { grep -E "error|warning: unused|undefined" "$work/$1.log" | head -20; tail -5 "$work/$1.log"; exit 1; }; cp "$build/$so" "$work/$1.so"
  grep -E "warning:" "$work/$1.log" | grep -E "radv_ps5_cs|radv_cmd_buffer|radv_query" | sort -u | head -5; }
snap() { rm -rf "$work/keep"; mkdir "$work/keep"; (cd "$src" && cp --parents src/amd/vulkan/{radv_cmd_buffer.c,radv_cmd_buffer.h,radv_query.c,radv_radeon_winsys.h,winsys/ps5/radv_ps5_cs.c,winsys/ps5/radv_ps5_winsys.h,winsys/ps5/radv_ps5_platform.c} "$work/keep"); }
back() { cp -r "$work/keep/." "$src/"; find "$work/keep" -type f -printf '%P\n' | (cd "$src" && xargs touch); }
snap; python3 "$here/model.py" "$src"; make_so old; back
patch -d "$src" -p1 -s < "$here/log.patch"; snap; python3 "$here/model.py" "$src"; make_so log; back
patch -d "$src" -p1 -s < "$here/split.patch"; snap; python3 "$here/model.py" "$src"; make_so new
# Faults that the comparison has to notice.
f=$src/src/amd/vulkan/radv_cmd_buffer.c
cp $f "$work/f.c"; python3 - "$f" <<'P'
import sys; p=sys.argv[1]; t=open(p).read(); a="if (cond_render->type != -1 && cmd_buffer->qf == RADV_QUEUE_GENERAL) {"; assert t.count(a)==1; open(p,"w").write(t.replace(a,"if (0) {"))
P
make_so fault_predicate; cp "$work/f.c" $f
sed -i 's/if (state->cond_render.enabled && meta)/if (0)/' $f; cmp -s "$work/f.c" $f && echo "NO FAULT MADE"; make_so fault_meta; cp "$work/f.c" $f
sed -i 's/^   state->dirty_dynamic |= RADV_DYNAMIC_ALL;/   state->dirty_dynamic |= RADV_DYNAMIC_ALL \& ~(RADV_DYNAMIC_VIEWPORT | RADV_DYNAMIC_VIEWPORT_WITH_COUNT | RADV_DYNAMIC_DEPTH_CLIP_NEGATIVE_ONE_TO_ONE);/; s/^   uint64_t dirty = RADV_CMD_DIRTY_ALL;/   uint64_t dirty = RADV_CMD_DIRTY_ALL \& ~RADV_CMD_DIRTY_VIEWPORT_STATE;/' $f; cmp -s "$work/f.c" $f && echo "NO FAULT MADE"; make_so fault_viewport; cp "$work/f.c" $f
sed -i 's/^      state->cond_render.enabled = false;$/      ;/' $f; cmp -s "$work/f.c" $f && echo "NO FAULT MADE"; make_so fault_clear; cp "$work/f.c" $f
sed -i 's/^      if (device->ws->cs_split)$/      if (0)/' $f; cmp -s "$work/f.c" $f && echo "NO FAULT MADE"; make_so fault_second; cp "$work/f.c" $f
cd "$work"; g() { glslangValidator -V --target-env vulkan1.3 "$@" > glsl.txt || { cat glsl.txt; exit 1; }; }
g -o spv/vert.spv "$here/split.vert"; g -DXFB -o spv/vertx.spv "$here/split.vert"; g -o spv/fraga.spv "$here/split.frag"; g -DB -o spv/fragb.spv "$here/split.frag"; g -o spv/comp.spv "$here/split.comp"
gcc -O1 -Wall -I "$src/include" "$here/split.c" -ldl -o split || exit 1
bad=0; declare -A found
echo "=== a new heap of N time stamps"
for n in 1000 131000 131072 196608 393216; do for v in old log new; do rm -f d; RADV_TEST_DUMP=d timeout 60 setarch -R ./split ./$v.so spv heap $n 2> err; r=$?; echo "$v n=$n: exit $r $(python3 -c "
import struct,os
d=open('d','rb').read() if os.path.exists('d') else b''; at=0; p=[]
while at<len(d):
    n,=struct.unpack_from('<I',d,at); p.append(n); at+=4+4*n
    while struct.unpack_from('<I',d,at)[0]: at+=20
    at+=20
print('submissions of',p,'words')") $(grep -a radv/ps5 err)"; [ $v = new ] && [ $r != 0 ] && bad=1; done; done
echo "=== the lines about words and slow submissions (limits set to 0)"
for v in log new; do for n in 1000 131000 393216; do RADV_TEST_LINES=1 timeout 60 ./split ./$v.so spv heap $n 2>&1 | grep -a radv/ps5 | sed "s/^/$v n=$n: /"; done; done
echo "=== what the lines say"
for v in log new; do
  r=no_draw_or_dispatch; [ $v = new ] && r=no_place_for_a_split
  RADV_TEST_LINES=1 timeout 60 ./split ./$v.so spv heap 1000 2> one; RADV_TEST_LINES=1 timeout 60 ./split ./$v.so spv joined 150000 2> two
  grep -aE "slow_submit|submit_words|a submission" one two
  if grep -aq "slow_submit seq=1 queue=0.0 " one && grep -aqE "submit_words .* put_off=none\) .* empty=1 \(ms=" one && grep -aqE "a submission holds .* queue=0.0 stream=1/1 .* put_off=unknown$" two &&
     { [ $v = new ] || { timeout 60 ./split ./log.so spv heap 131072 2>&1 | grep -aqE "queue=0.0 stream=1/1 .* put_off=$r$"; }; }
  then echo "$v: the lines are as expected"; else echo "$v: THE LINES ARE NOT AS EXPECTED"; bad=1; fi
done
echo "=== the lines about sparse binds (limits set to 0)"
for v in old log; do RADV_TEST_LINES=1 timeout 60 ./split ./$v.so spv sparse 2>&1 | grep -aE "sparse|split.c|= -" | sed "s/^/$v: /"; echo "$v exit ${PIPESTATUS[0]}"; done
got=$(RADV_TEST_LINES=1 timeout 60 ./split ./log.so spv sparse 2>&1 | grep -a slow_sparse | grep -oE "fills=.*" | tr -d "\n")
want="fills=1 changes=0 takes=0 empty=0 small=0 freshfills=1 changes=0 takes=0 empty=0 small=0fills=0 changes=1 takes=0 empty=0 small=0fills=0 changes=0 takes=1 empty=0 small=0fills=0 changes=0 takes=0 empty=1 small=0fills=1 changes=0 takes=0 empty=0 small=0fills=0 changes=0 takes=1 empty=0 small=1fills=1 changes=0 takes=0 empty=0 small=0"
[ "$got" = "$want" ] && echo "as expected: fill (fresh), fill, change, take, nothing, fill, take by a small block, fill" || { echo "NOT AS EXPECTED: $got"; bad=1; }
echo "=== the state at every draw, split against not split"
for v in old new fault_predicate fault_meta fault_viewport fault_clear fault_second; do for c in plain cond clear xfb query second; do
  rm -f p_$v$c; RADV_TEST_SPLIT=never RADV_TEST_DUMP=p_$v$c setarch -R ./split ./$v.so spv $c 2> err || { echo "FAILED $v $c"; cat err; bad=1; continue; }
  for where in draw stamp; do rm -f s_$v${c}_$where; RADV_TEST_SPLIT=$where RADV_TEST_DUMP=s_$v${c}_$where setarch -R ./split ./$v.so spv $c 2> err || { echo "FAILED $v $c $where"; cat err; bad=1; continue; }
    echo "--- $v $c, split before each $where"; python3 "$here/pm4.py" p_$v$c s_$v${c}_$where > cmp_${v}_${c}_$where.txt; r=$?; found[$v]=$((${found[$v]:-0} + r)); if [ $v = new ]; then bad=$((bad + r)); cat cmp_${v}_${c}_$where.txt; else grep -vE "^   " cmp_${v}_${c}_$where.txt | head -12; fi; echo "exit $r"; done; done; done
echo "=== the state at every draw without a split, old against new"; for c in plain cond clear xfb query second; do echo -n "$c: "; python3 "$here/pm4.py" --same p_old$c p_new$c || bad=1; done
for v in "${!found[@]}"; do echo "$v: ${found[$v]} comparison(s) with a difference"; done
for v in fault_predicate fault_meta fault_viewport fault_clear fault_second; do [ "${found[$v]}" = 0 ] && { echo "THE FAULT $v WAS NOT FOUND"; bad=1; }; done
exit $((bad > 0))
