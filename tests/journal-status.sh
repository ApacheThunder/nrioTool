#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
d=$(mktemp -d)
trap 'rm -r "$d"' EXIT
flags="-Wall -Wextra -Werror -fsanitize=address,undefined"
cc $flags -c XuluMenu/arm9/source/native/save-record.c -o "$d/record.o"
c++ $flags -std=c++17 -no-pie tests/journal-status.cpp "$d/record.o" -o "$d/check"
(cd "$d" && ./check "$@")
