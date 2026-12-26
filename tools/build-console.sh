#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Compiles core and its console back end for the PS5, and checks that every system call it needs is a name the
# SDK's stubs know. Usage: build-console.sh <folder with the unpacked ps5-payload-sdk> [output folder]
set -euo pipefail
cd "$(dirname "$0")/.."
target=$(find "$1" -type d -path '*/target/include' -print -quit)
[ -n "$target" ] || { echo "no target/include below $1" >&2; exit 1; }
target=${target%/include}
out=${2:-build-console}
clang=${CLANG:-clang-18} nm=${LLVM_NM:-llvm-nm-18}
mkdir -p "$out"
for source in core/src/*.c platform/ps5/*.c; do
  "$clang" -target x86_64-sie-ps5 -fvisibility-nodllstorageclass=default -isystem "$target/include" -std=gnu11 -O2 \
    -fno-stack-protector -fno-plt -femulated-tls -Wall -Wextra -Werror -Icore/include -c "$source" \
    -o "$out/$(basename "$source" .c).o"
done
"$nm" -D --defined-only "$target"/lib/libkernel*.so 2>/dev/null | awk '{print $NF}' | sort -u > "$out/known.txt"
"$nm" -u "$out"/mem_ps5.o | awk '{print $NF}' | grep '^sce' | sort -u > "$out/needed.txt"
missing=$(comm -23 "$out/needed.txt" "$out/known.txt")
[ -s "$out/needed.txt" ] || { echo "no system calls found: the check is broken" >&2; exit 1; }
[ -z "$missing" ] || { echo "not in the SDK's libkernel:" $missing >&2; exit 1; }
echo "$(ls "$out"/*.o | wc -l) objects, $(wc -l < "$out/needed.txt") system calls, all known"
