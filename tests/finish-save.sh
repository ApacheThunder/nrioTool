#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined -no-pie \
  -ffunction-sections -fdata-sections -Wl,--gc-sections -Iarm9/source tests/finish-save.c \
  XuluMenu/arm9/source/native/save-record.c -o "$tmp/check"
(cd "$tmp" && ./check)
