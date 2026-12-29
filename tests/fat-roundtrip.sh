#!/bin/sh
# Needs dosfstools and mtools. Never modifies a supplied image or device.
set -eu
root=$(realpath "$(dirname "$0")/..")
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
cd "$d"
cc -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -O2 -I"$root/arm9/source" \
  "$root/tests/fat-roundtrip.c" "$root/arm9/source/diagnostics/fat-audit.c" -lz -o check
for bits in 12 16 32; do
 case $bits in 12) mb=2;; 16) mb=32;; 32) mb=128;; esac
 truncate -s "${mb}M" test.img
 mkfs.fat -I -F "$bits" test.img
 mmd -i test.img ::/games
 mmd -i test.img ::/games/subfolder
 mcopy -i test.img check "::/games/subfolder/Reproducible test file.bin"
 mcopy -i test.img check "::/games/second.bin"
 ./check
 cmp test.img fixed.img
 fsck.fat -n fixed.img
 echo "PASS restored FAT$bits image byte-for-byte"
 rm test.img fixed.img UNDO.BIN
done
