#!/bin/sh
# SPDX-License-Identifier: MIT
# Runs threads.c on FreeBSD against threads in known waits. Needs a kernel with 1088-byte records (amd64).
set -eu
cd "$(dirname "$0")"
out=${1:-/tmp/threads-test}
mkdir -p "$out"
flags="-std=gnu11 -O2 -Wall -Wextra -Werror"
cc $flags -o "$out/threads" threads.c
cc $flags -pthread -o "$out/tpwaiters" waiters.c
"$out/tpwaiters" > "$out/ready" &
trap 'pkill -9 tpwaiters || true' EXIT
until grep -q ready "$out/ready"; do sleep 1; done
"$out/threads" tpwaiters > "$out/report"
cat "$out/report"
bad=0
expect() { # name of the thread, pattern
  # the first process only: the vfork child has a record of its own
  grep -E "^tid=.* name=$1\$" "$out/report" | head -1 | grep -qE "$2" || { echo "NOT AS EXPECTED: $1 should match $2"; bad=1; }
}
expect w-sleep 'state=sleep wait=nanslp .* ran=0us switched=0 '
expect w-read-1 'state=sleep wait=piperd .* for=[1-9][0-9]*s .* switched=0 '
expect w-mutex 'state=sleep wait=(uwait|umtx)'
expect w-spin 'state=run .* ran=[1-9][0-9]{4,}us'
expect w-fork 'state=sleep\(kernel\) wait=ppwait'
one=$(grep -E ' name=w-read-1$' "$out/report" | head -1 | grep -oE 'channel=[^ ]+')
two=$(grep -E ' name=w-read-2$' "$out/report" | head -1 | grep -oE 'channel=[^ ]+')
[ -n "$one" ] && [ "$one" = "$two" ] || { echo "NOT AS EXPECTED: the two readers of one pipe wait on $one and $two"; bad=1; }
grep -q '^threads: done$' "$out/report" || { echo "NOT AS EXPECTED: no end"; bad=1; }
code=0; "$out/threads" no-such-process > "$out/none" || code=$?
[ $code = 2 ] && grep -q 'no such process among' "$out/none" || { echo "NOT AS EXPECTED: exit $code without the process"; bad=1; }
[ $bad = 0 ] && echo "as expected"
exit $bad
