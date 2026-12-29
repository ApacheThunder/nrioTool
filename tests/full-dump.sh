#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=c11 -D_POSIX_C_SOURCE=200809L -O2 -Wall -Wextra -Werror -Iarm9/source \
    tests/full-dump.c arm9/source/dump-cart/full-dump.c -Wl,--wrap=write,--wrap=fsync -lz -o "$tmp/full"
cc -std=c11 -O2 -Wall -Wextra -Werror -Iarm9/source \
    tests/nand-dump.c arm9/source/dump-cart/nand-dump.c -o "$tmp/stream"
(cd "$tmp" && ./stream && ./full)
