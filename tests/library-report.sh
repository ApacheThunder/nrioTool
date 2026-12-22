#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
flags="-O2 -Wall -Wextra -Werror -fsanitize=address,undefined -ffunction-sections -fdata-sections"
cc $flags -Iarm9/source -Itests/mocks/archive -c arm9/source/recovery_nand/restore.c -o "$t/crc.o"
c++ $flags -std=c++17 -no-pie -Iarm9/source tests/library-report.cpp "$t/crc.o" -Wl,--gc-sections,--wrap=read,--wrap=__read_chk -o "$t/check"
(cd "$t" && ./check)
