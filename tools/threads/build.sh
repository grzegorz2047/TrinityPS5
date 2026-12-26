#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Builds threads.c as a payload. Usage: build.sh <folder with the unpacked ps5-payload-sdk> <output file>
# Then says what the source takes from the system. The SDK's startup code is not in that list: before main it changes
# the payload's own rights through kernel memory, as in every payload, and looks up the libraries it needs.
set -euo pipefail
sdk=$(cd "$(dirname "$(find "$1" -name prospero-clang -print -quit)")/.." && pwd)
"$sdk/bin/prospero-clang" -std=gnu11 -O2 -Wall -Wextra -Werror -Wl,--as-needed -o "$2" "$(dirname "$0")/threads.c"
"$sdk/bin/prospero-strip" "$2" || true
echo "imports of the source:"
"$sdk/bin/prospero-clang" -std=gnu11 -O2 -c -o "$2.o" "$(dirname "$0")/threads.c"
llvm-nm -u "$2.o" 2>/dev/null | awk '{print $NF}' | sort | tr '\n' ' ' || true
rm -f "$2.o"
echo; echo "libraries:"; llvm-readelf -d "$2" | grep NEEDED
sha256sum "$2"
