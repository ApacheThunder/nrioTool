#!/bin/sh
set -eu
capture=$(realpath "${1:?Pass the DS-Linker interleaved block-0 capture}")
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
"${HOST_CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -ffunction-sections -fdata-sections \
    -Iarm9/source -Itests/mocks/archive tests/arm7-spare-repair.c \
    arm9/source/recovery_nand/restore.c -Wl,--gc-sections -o "$tmp/check"
"$tmp/check" "$capture"
