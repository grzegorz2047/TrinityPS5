#!/bin/bash
# SPDX-License-Identifier: MIT
# console_heap.sh SDK KIT: build the console's heap for the computer (see console_heap.c). SDK is a checkout of
# PS5_PayloadSDK with the patches that the driver is built with.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); p=$1/platform; o=$(mktemp -d); trap 'rm -r "$o"' EXIT
f=(-std=gnu11 -O2 -g -fPIC -fno-builtin -ftls-model=initial-exec -Wall -Werror=implicit-function-declaration -I "$p/include" -I "$p/src")
gcc "${f[@]}" -Wno-unused-parameter -c "$here/console_heap.c" -o "$o/a.o"
gcc "${f[@]}" -w -c "$p/src/dlmalloc/mspace.c" -o "$o/b.o"
gcc "${f[@]}" -w -c "$p/src/placement.c" -o "$o/c.o"
gcc -shared -o "$2/console_heap.so" "$o"/[abc].o -lpthread
nm -D "$2/console_heap.so" | grep -E " U (sce|ps5|mspace)" && exit 1
gcc -std=gnu11 -O1 -Wall -Werror "$here/console_heap_test.c" -o "$o/test" -ldl -lpthread
LD_PRELOAD=$2/console_heap.so "$o/test"
