#!/bin/sh
# SPDX-License-Identifier: MIT
# Runs threads.c on FreeBSD against threads in known waits. Needs a kernel with 1088-byte records (amd64).
# Not covered: state=lock, and waits for the kernel's sx and lockmgr locks, which a program cannot bring about at will.
set -eu
cd "$(dirname "$0")"
out=$(mktemp -d /tmp/threads-test.XXXXXX)
flags="-std=gnu11 -O2 -Wall -Wextra -Werror -pthread"
cc $flags -o "$out/threads" threads.c
# as a kernel would answer that has 8 bytes more in its records, at one of these places
for gap in 72 394 472 604 896 928 1088; do cc $flags -DTEST_GAP_AT=$gap -o "$out/threads-$gap" threads.c; done
# as a kernel would answer that does not know every question: only these kinds (0 all, 8 processes, 17 and 24 threads)
knows() { name=$1; set=0; shift; for kind; do set=$((set | 1 << kind)); done; cc $flags -DTEST_KNOWS=$set -o "$out/$name" threads.c; }
knows threads-all 0 8
knows threads-inc 8 24
knows threads-one 8 17
knows threads-none 1 8
cc $flags -DTEST_KNOWS=257 -DTEST_GAP_AT=472 -o "$out/threads-all-472" threads.c
cc $flags -o "$out/tpwaiters" waiters.c
"$out/tpwaiters" "$out/locked" > "$out/ready" &
trap 'pkill -9 tpwaiters || true' EXIT
for i in $(jot 30); do grep -q ready "$out/ready" && break; sleep 1; done
pid=$(sed -n 's/^ready //p' "$out/ready")
[ -n "$pid" ] || { echo "the waiters did not start"; exit 1; }
bad=0
say() { echo "NOT AS EXPECTED: $*"; bad=1; }
expect() { # start of the line, name of the thread, pattern
  line=$(grep -E "^$1.* name=$2\$" "$out/parent" | head -1)
  echo "$line" | grep -qE "$3" || say "$2 should match $3, but is: $line"
}
channel() { grep -E "^$1.* name=$2\$" "$out/parent" | head -1 | grep -oE 'channel=[^ ]+' || true; }
none='lock="" .*switched=0 channel=0x[0-9a-f]{8,} thread=0xf[0-9a-f]{15} '
check() { # program, what it must say about the layout
  echo "=== $1"
  "$out/$1" tpwaiters > "$out/report"
  cat "$out/report"
  # only what was said about the parent; its children match the name as well
  awk -v start="== pid=$pid " '/^== /{on = index($0, start) == 1} on' "$out/report" > "$out/parent"
  expect tid=[0-9] w-sleep "state=sleep wait=\"nanslp\" $none"
  expect tid=[0-9] w-sleep 'for=[1-9][0-9]?s on=[-?] .* ran=0us '
  expect tid=[0-9] w-read-1 "state=sleep wait=\"piperd\" $none"
  expect tid=[0-9] w-read-1 'for=[1-9][0-9]?s on=[-?] '
  expect tid=[0-9] w-mutex "state=sleep wait=\"(uwait|umtx)[a-z]*\" $none"
  expect tid=[0-9] w-spin 'state=run wait="" lock="" for=\? on=[0-9?-]+ .* ran=[1-9][0-9]{4,}us switched=[0-9]+ '
  expect tid=[0-9] w-fork 'state=sleep\(no-signal\) wait="ppwait" .* for=[0-9]+s .* flags=0x[0-9a-f]*[4-7c-f] '
  expect 'SAME WAIT pid=' o-read 'state=sleep wait="piperd" '
  expect 'other pid=' o-lockf 'wait="lockf" '
  [ "$(channel tid= w-read-1)" = "$(channel tid= w-read-2)" ] || say "the readers of one pipe are on two channels"
  grep -qE '^SAME WAIT .*wait="nanslp"' "$out/parent" && say "a sleep by the clock counts as the same wait"
  grep -qE "^== pid=$pid comm=tpwaiters threads=7 " "$out/report" || say "not seven threads"
  grep -qE '^threads: done$' "$out/report" || say "no end"
  grep '^  failed' "$out/report" && say "a question to the kernel failed"
  grep -qF "$2 (-1" "$out/report" || say "the layout should be $2"
  return 0
}
wide="8 more than FreeBSD's; moved by:"
check threads "0 more than FreeBSD's; moved by: cpu 0, tid 0, switches 0, thread 0, flags 0"
check threads-472 "$wide cpu -1, tid 8, switches 8, thread 8, flags 8"
check threads-604 "$wide cpu 0, tid 0, switches 8, thread 8, flags 8"
check threads-896 "$wide cpu 0, tid 0, switches 0, thread 8, flags 8"
check threads-928 "$wide cpu 0, tid 0, switches 0, thread 0, flags 8"
check threads-1088 "$wide cpu 0, tid 0, switches 0, thread 0, flags 0"
same="0 more than FreeBSD's; moved by: cpu 0, tid 0, switches 0, thread 0, flags 0"
check threads-all "$same"
grep -q 'one process: kind -1; of all: kind 0 ' "$out/report" || say "it should pick from kind 0"
check threads-inc "$same"
grep -q 'one process: kind -1; of all: kind 24 ' "$out/report" || say "it should pick from kind 24"
check threads-all-472 "$wide cpu -1, tid 8, switches 8, thread 8, flags 8"
echo "=== threads-one"
"$out/threads-one" tpwaiters > "$out/report" || say "it should do without the other processes"
cat "$out/report"
grep -q 'one process: kind 17; of all: kind -1 ' "$out/report" &&
  grep -q 'switches 0, thread -1, flags -1' "$out/report" &&
  grep -qE '^tid=[0-9]+ state=sleep\(signal\?\) wait="piperd" .* name=w-read-1$' "$out/report" ||
  say "it should give the threads of the process alone"
echo "=== threads-none"
"$out/threads-none" tpwaiters > "$out/report" && say "without a list of threads it should stop"
cat "$out/report"
grep -q 'no question gives the threads' "$out/report" && grep -q '^  kind 8: known, ' "$out/report" &&
  grep -q '^  kind 17: No such file or directory, ' "$out/report" &&
  ! grep -qE '^(==|threads: done|--)' "$out/report" || say "it should say what the kernel knows"
# moved fields before the names: it must say so and stop, and give the places
for gap in 72 394; do
  echo "=== threads-$gap"
  "$out/threads-$gap" tpwaiters > "$out/report" && say "a layout it cannot know was taken for good"
  cat "$out/report"
  grep -q 'nothing else is read' "$out/report" && ! grep -qE '^(==|threads: done|--)' "$out/report" ||
    say "it should have stopped"
done
grep -q "the helper's name is at .*: 402\]" "$out/report" || say "the name should be found at 402"
code=0; "$out/threads" no-such-process > "$out/none" || code=$?
[ $code = 2 ] && grep -q 'no such process among' "$out/none" &&
  grep -q " pid=$pid threads=7 comm=tpwaiters" "$out/none" ||
  say "exit $code without the process: $(head -5 "$out/none")"
[ $bad = 0 ] && echo "as expected"
exit $bad
