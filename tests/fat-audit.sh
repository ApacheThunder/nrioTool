#!/bin/sh
set -eu
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
src=$(realpath "$(dirname "$0")/../arm9/source")
cc -std=c11 -Wall -Wextra -Werror "$src/../../tests/mounted-mirror.c" -o "$tmp/pair"
"$tmp/pair"
cc -std=c11 -Wall -Wextra -Werror "$src/../../tests/menu-fat.c" -o "$tmp/menu-fat"
"$tmp/menu-fat"
cc -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -O2 -ffunction-sections -fdata-sections \
  -Wl,--gc-sections -fsanitize=address,undefined -no-pie -I"$src" "$src/../../tests/fat-audit.c" \
  "$src/diagnostics/fat-audit.c" "$src/udisk/runtime.c" -lz -o "$tmp/test"
if [ "$#" -gt 0 ]; then "$tmp/test" "$@"; else (cd "$tmp" && ./test); fi
