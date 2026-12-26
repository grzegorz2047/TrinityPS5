#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Builds threads.c as a payload. Usage: build.sh <folder with the unpacked ps5-payload-sdk> <output file>
# Then says what it takes from the system, so that a reader sees that nothing in it changes another process.
set -euo pipefail
sdk=$(cd "$(dirname "$(find "$1" -name prospero-clang -print -quit)")/.." && pwd)
"$sdk/bin/prospero-clang" -std=gnu11 -O2 -Wall -Wextra -Werror -o "$2" "$(dirname "$0")/threads.c"
"$sdk/bin/prospero-strip" "$2" || true
echo "imports of the program itself:"
"$sdk/bin/prospero-clang" -std=gnu11 -O2 -c -o "$2.o" "$(dirname "$0")/threads.c"
llvm-nm -u "$2.o" 2>/dev/null | awk '{print $NF}' | sort | tr '\n' ' ' || true
rm -f "$2.o"
echo; sha256sum "$2"
