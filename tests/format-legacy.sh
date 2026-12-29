#!/bin/sh
# Optional argument is an interleaved DS-Linker capture. All writes stay in RAM.
set -eu
src=$(dirname "$0")/../arm9/source
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=c11 -O2 -ffunction-sections -fdata-sections -Wl,--gc-sections -Wall -Wextra -Werror \
   -I"$src" "$(dirname "$0")/format-legacy.c" "$src/udisk/format-native.c" \
   "$src/udisk/runtime.c" "$src/udisk/payload.c" -o "$tmp/test"
"$tmp/test" "$@"
