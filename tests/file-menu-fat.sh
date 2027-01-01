#!/bin/bash
# Linux only. Run inside a private mount namespace using disposable sparse images.
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ $(readlink /proc/self/ns/mnt) == "$(readlink /proc/1/ns/mnt)" ]]; then
    echo "Run with unshare -m --propagation private bash tests/file-menu-fat.sh" >&2
    exit 1
fi
t=$(mktemp -d)
cleanup() {
    cd /
    for dir in "$t/cart:" "$t/sd:"; do
        if mountpoint -q "$dir"; then umount "$dir" || return 1; fi
    done
    rm -rf -- "$t"
}
trap cleanup EXIT
flags=(-O1 -Wall -Wextra -Werror -fsanitize=address,undefined)
gcc "${flags[@]}" -c arm9/source/udisk/menu/udisk-setup-io.c -o "$t/io.o"
g++ -std=c++17 "${flags[@]}" -no-pie tests/file-menu.cpp "$t/io.o" \
    -Wl,--wrap=rename,--wrap=fopen,--wrap=mkdir,--wrap=unlink -lz -o "$t/test"
unzip -p assets/starter.zip xmenu.dat > "$t/stock"
# Supply an archived build and optional replacement for a real upgrade.
rom=$(realpath "${2:-XuluMenu/xmenu.dat}")
if [[ -n ${1:-} ]]; then
    prior=$(realpath "$1")
else
    prior="$t/prior.dat"
    python3 - "$rom" "$prior" <<'PYTHON'
from pathlib import Path
import sys
data = bytearray(Path(sys.argv[1]).read_bytes())
data[-1] ^= 1
Path(sys.argv[2]).write_bytes(data)
PYTHON
fi
cd "$t"
mkdir cart: sd: nitro:
# Include a small FAT12 volume and a FAT16 volume with 32 KiB clusters.
for spec in 120:12:64 512:16 1024:16 2032:16:64 2048:32; do
    IFS=: read -r mib fat sectors <<< "$spec"
    cluster=()
    if [[ -n $sectors ]]; then cluster=(-s "$sectors"); fi
    for start in interrupted-copy first stock missing unknown; do
        truncate -s 0 cart.img sd.img
        truncate -s "${mib}M" cart.img
        truncate -s 128M sd.img
        mkfs.fat -F "$fat" "${cluster[@]}" cart.img
        mkfs.fat -F 32 sd.img
        phases=("$start" repeat-old upgrade repeat)
        if [[ $start == first ]]; then
            phases+=(restore)
        else
            phases+=(interrupt review-gap resume)
        fi
        phases+=(review-finish finish stock-check reinstall repeat-final late-sd review-late-sd)
        if [[ $start == missing || $start == unknown ]]; then
            phases=("$start" "review-$start")
        fi
        if [[ $start == interrupted-copy ]]; then
            phases=(interrupted-copy retry-copy review-copy)
        fi
        for phase in "${phases[@]}"; do
            opts=loop,nosuid,nodev,noexec
            case "$phase" in repeat*|review-*|stock-check) opts+=,ro ;; esac
            for vol in cart sd; do mount -t vfat -o "$opts" "$vol.img" "$vol:"; done
            if [[ $phase == retry-copy ]]; then df -B1 cart:; fi
            ./test "$rom" "$t/stock" "$phase" "$prior"
            for vol in cart sd; do
                umount "$vol:"
                fsck.fat -n "$vol.img"
            done
        done
        echo "PASS ${mib} MiB FAT${fat} ${phases[*]}"
    done
done
