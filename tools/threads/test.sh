#!/bin/sh
# SPDX-License-Identifier: MIT
# Runs threads.c on FreeBSD against threads in known waits. Needs a kernel with 1088-byte records (amd64).
# Not covered: state=lock, and waits for the kernel's sx and lockmgr locks, which a program cannot bring about at will.
set -eu
cd "$(dirname "$0")"
out=$(mktemp -d /tmp/threads-test.XXXXXX)
flags="-std=gnu11 -O2 -Wall -Wextra -Werror"
cc $flags -o "$out/threads" threads.c
cc $flags -pthread -o "$out/tpwaiters" waiters.c
"$out/tpwaiters" "$out/locked" > "$out/ready" &
trap 'pkill -9 tpwaiters || true' EXIT
for i in $(jot 30); do grep -q ready "$out/ready" && break; sleep 1; done
pid=$(sed -n 's/^ready //p' "$out/ready")
[ -n "$pid" ] || { echo "the waiters did not start"; exit 1; }
"$out/threads" tpwaiters > "$out/report"
cat "$out/report"
# only what was said about the parent; its children match the name as well
awk -v start="== pid=$pid " '/^== /{on = index($0, start) == 1} on' "$out/report" > "$out/parent"
bad=0
say() { echo "NOT AS EXPECTED: $*"; bad=1; }
expect() { # start of the line, name of the thread, pattern
  line=$(grep -E "^$1.* name=$2\$" "$out/parent" | head -1)
  echo "$line" | grep -qE "$3" || say "$2 should match $3, but is: $line"
}
none='lock="" .*switched=0 channel=0x[0-9a-f]{8,} thread=0x[0-9a-f]{8,} '
expect tid= w-sleep "state=sleep wait=\"nanslp\" $none"
expect tid= w-sleep 'for=[1-9][0-9]?s on=- .* ran=0us '
expect tid= w-read-1 "state=sleep wait=\"piperd\" $none"
expect tid= w-read-1 'for=[1-9][0-9]?s on=- '
expect tid= w-mutex "state=sleep wait=\"(uwait|umtx)[a-z]*\" $none"
expect tid= w-spin 'state=run wait="" lock="" for=\? on=[0-9-]+ .* ran=[1-9][0-9]{4,}us switched=[0-9]+ '
expect tid= w-fork 'state=sleep\(no-signal\) wait="ppwait" .* for=[0-9]+s '
expect 'SAME WAIT pid=' o-read 'state=sleep wait="piperd" '
expect 'other pid=' o-lockf 'wait="lockf" '
channel() { grep -E "^$1.* name=$2\$" "$out/parent" | head -1 | grep -oE 'channel=[^ ]+' || true; }
[ "$(channel tid= w-read-1)" = "$(channel tid= w-read-2)" ] || say "the readers of one pipe are on two channels"
grep -qE '^SAME WAIT .*wait="nanslp"' "$out/parent" && say "a sleep by the clock counts as the same wait"
grep -E '^threads: done$' "$out/report" > /dev/null || say "no end"
grep '^  failed' "$out/report" && say "a question to the kernel failed"
code=0; "$out/threads" no-such-process > "$out/none" || code=$?
[ $code = 2 ] && grep -q 'no such process among' "$out/none" && grep -q " pid=$pid threads=7 comm=tpwaiters" "$out/none" ||
  say "exit $code without the process: $(head -5 "$out/none")"
[ $bad = 0 ] && echo "as expected"
exit $bad
