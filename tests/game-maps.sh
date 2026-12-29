#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined -no-pie \
  -Iarm9/source -Itests/mocks/archive -IXuluMenu/arm9/source tests/game-maps.c \
  XuluMenu/arm9/source/native/retail-slot.c -o "$tmp/check"
if [ "$#" -gt 0 ]; then set -- "$(realpath "$1")"; fi
(cd "$tmp" && mkdir sd: && ./check "$@")
