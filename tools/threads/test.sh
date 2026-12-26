#!/bin/sh
# SPDX-License-Identifier: MIT
# Runs threads.c on FreeBSD against threads in known waits. Needs a kernel with 1088-byte records (amd64).
# Not covered: state=lock, and waits for the kernel's sx and lockmgr locks, which a program cannot bring about at will.
set -eu
cd "$(dirname "$0")"
out=$(mktemp -d /tmp/threads-test.XXXXXX)
flags="-std=gnu11 -O2 -Wall -Wextra -Werror -pthread"
all=
# as other kernels might answer:
build() { name=$1; shift; all="$all $name"; cc $flags "$@" -o "$out/$name" threads.c; }
build threads
for gap in 72 394 420 472 604 896 928 1088; do build threads-$gap -DTEST_GAP_AT=$gap; done # 8 bytes more, at this place
# only these questions are known: 1 all, 256 processes, 1 << 17 threads by pid, 21 by uid, 24 all with threads
build threads-all -DTEST_KNOWS=257 -DTEST_GAP_AT=1088
build threads-inc "-DTEST_KNOWS=(256|1<<24)"
build threads-pid "-DTEST_KNOWS=(256|1<<17)" -DTEST_GAP_AT=472
build threads-uid "-DTEST_KNOWS=(256|1<<21)"
build threads-first -DTEST_KNOWS=256
build threads-noread -DTEST_NO_READ=0   # gives the size, not the records
build threads-own '-DTEST_EDIT="o"'     # "all" gives this program's threads only
build threads-procs '-DTEST_EDIT="p"'   # "all" gives one record for each process
build threads-few '-DTEST_EDIT="l"'     # "all" gives one thread only of each other process
build threads-swapped '-DTEST_EDIT="f"' # the first thread is not the one that sleeps
build threads-hidden '-DTEST_EDIT="c"'  # no channels
build threads-names '-DTEST_EDIT="n"'   # no names of threads
build threads-tids '-DTEST_EDIT="t"'    # other numbers of threads than a program is told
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
# all at once, for each takes ten seconds
runs=
for name in $all; do
  { code=0; "$out/$name" tpwaiters > "$out/$name.txt" || code=$?; echo $code > "$out/$name.code"; } &
  runs="$runs $!"
done
wait $runs
run() { # program, the code it should end with; then what is said about the parent is in one file, its children match too
  echo "=== $1"
  code=$(cat "$out/$1.code"); cp "$out/$1.txt" "$out/report"
  cat "$out/report"
  [ $code = "$2" ] || say "$1 ended with $code, not $2"
  awk -v a="-- pid=$pid: " -v b=" of pid=$pid, no-signal" '
    /^(--|asking|process |threads:)/{on = (index($0, a) == 1 && /ran=/) || (index($0, "-- other") == 1 && index($0, b))}
    on' "$out/report" > "$out/parent"
}
has() { grep -qE "$1" "$out/report" || say "it should say: $1"; }
hasnt() { if grep -qE "$1" "$out/report"; then say "it should not say: $1"; fi; }
first() { has "^== pid=$pid comm=tpwaiters state=sleep .* first thread:\$"; has '^tid=\? state=sleep\(signal\?\) wait="nanslp" lock="" for=[1-9][0-9]*s on=\? '; }
check() { # program, what it must say about the layout, code
  run "$1" "${3:-0}"
  first
  expect tid=[0-9] w-sleep "state=sleep wait=\"nanslp\" $none"
  expect tid=[0-9] w-sleep 'for=[1-9][0-9]*s on=[-?] .* ran=0us '
  expect tid=[0-9] w-read-1 "state=sleep wait=\"piperd\" $none"
  expect tid=[0-9] w-read-1 'for=[1-9][0-9]*s on=[-?] '
  expect tid=[0-9] w-mutex "state=sleep wait=\"(uwait|umtx)[a-z]*\" $none"
  expect tid=[0-9] w-spin 'state=run wait="" lock="" for=\? on=[0-9?-]+ .* ran=[1-9][0-9]{4,}us switched=[0-9]+ '
  expect tid=[0-9] w-fork 'state=sleep\(no-signal\) wait="ppwait" .* for=[0-9]+s .* flags=0x[0-9a-f]*[4-7c-f] '
  if [ "${4:-all}" = all ]; then
    expect 'SAME WAIT pid=' o-read 'state=sleep wait="piperd" '
    expect 'other pid=' o-lockf 'wait="lockf" '
  else
    has '^-- of other processes only the first threads are known$'
    has '^process pid=[0-9]+ comm=tpwaiters first: .* name=o-lockf$'
  fi
  [ "$(channel tid= w-read-1)" = "$(channel tid= w-read-2)" ] || say "the readers of one pipe are on two channels"
  if grep -qE '^SAME WAIT .*wait="nanslp"' "$out/parent"; then say "a sleep by the clock counts as the same wait"; fi
  has "^-- pid=$pid: 7 threads"
  has '^threads: done$'
  hasnt 'tid=0 state=sleep\(no-signal\)|INCOMPLETE'
  grep -qF "$2 (-1" "$out/report" || say "the layout should be $2"
}
same="0 more than FreeBSD's; moved by: cpu 0, tid 0, switches 0, thread 0, flags 0"
wide="8 more than FreeBSD's; moved by:"
check threads "$same"
hasnt '^  no (size|records|question|memory)'
check threads-472 "$wide cpu -1, tid 8, switches 8, thread 8, flags 8"
check threads-604 "$wide cpu 0, tid 0, switches 8, thread 8, flags 8"
check threads-896 "$wide cpu 0, tid 0, switches 0, thread 8, flags 8"
check threads-928 "$wide cpu 0, tid 0, switches 0, thread 0, flags 8"
check threads-1088 "$wide cpu 0, tid 0, switches 0, thread 0, flags 0"
check threads-all "$wide cpu 0, tid 0, switches 0, thread 0, flags 0"
has 'asked for with kind 0$'
check threads-inc "$same"
has 'asked for with kind 24$'
check threads-pid "$wide cpu -1, tid 8, switches 8, thread 8, flags 8" 0 first
has 'asked for with kind 17$'
check threads-uid "$same" 0 first
has 'asked for with kind 21$'
has '^process pid=[0-9]+ comm=init first: tid=[1-9][0-9]* state=sleep wait="wait" '
for other in noread own procs; do
  check threads-$other "$same"
  has 'asked for with kind 24$'
done
run threads-first 3
first
has '^  no question gives the threads$'
has '^process pid=[0-9]+ comm=tpwaiters first: .* name=o-lockf$'
has '^threads: done, INCOMPLETE$'
run threads-few 3
has '^  INCOMPLETE: the process has 7 threads$'
has '^threads: done, INCOMPLETE$'
check threads-swapped "$same"
has '^once more, with a new thread'
run threads-hidden 0
has 'channels hidden, times of sleep right'
has '^tid=[0-9]+ state=sleep\(no-signal\) wait="ppwait" lock="" for=[0-9]+s .* name=w-fork$'
run threads-names 0
has "the thread's name is not in the record"
has '^tid=[0-9]+ state=sleep wait="piperd" lock="" for=[1-9]'
run threads-tids 0
has 'cpu -1, tid -1, switches -1, thread -1, flags -1'
has '^  own record, words that are not 0: 0:[0-9a-f]+ '
has '^tid=\? state=sleep\(signal\?\) wait="piperd" lock="" for=[1-9][0-9]*s .* name=w-read-1$'
# moved fields before the names: it must say so and stop, and give the places
for gap in 72 394 420; do
  run threads-$gap 1
  has 'nothing is said about other processes'
  has '^  own record, words that are not 0: '
  [ $gap != 394 ] || has "the thread's name is at 402\$"
  hasnt '^(==|threads: done|--|process |tid=)'
done
code=0; "$out/threads" no-such-process > "$out/report" || code=$?
[ $code = 2 ] || say "it ended with $code without the process"
has '^no such process among [0-9]+$'
has "^process pid=$pid comm=tpwaiters first: .* wait=\"nanslp\" "
has 'other pid=.* wait="ppwait" .* name=w-fork$'
has '^== NOT the one looked for, only the largest: pid='
hasnt 'tid=0 state=sleep\(no-signal\)'
[ $bad = 0 ] && echo "as expected"
exit $bad
