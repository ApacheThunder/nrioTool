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
flags=(-Wall -Wextra -Werror -fsanitize=address,undefined)
gcc "${flags[@]}" -c arm9/source/udisk/menu/udisk-setup-io.c -o "$t/io.o"
g++ -std=c++17 "${flags[@]}" -no-pie tests/file-menu.cpp "$t/io.o" \
    -Wl,--wrap=rename,--wrap=fopen,--wrap=mkdir,--wrap=unlink -lz -o "$t/test"
unzip -p assets/starter.zip xmenu.dat > "$t/stock"
rom="$PWD/XuluMenu/xmenu.dat"
cd "$t"
mkdir cart: sd: nitro:
for spec in 512:16 1024:16 2048:32; do
    for start in first stock; do
        truncate -s 0 cart.img sd.img
        truncate -s "${spec%:*}M" cart.img
        truncate -s 128M sd.img
        mkfs.fat -F "${spec#*:}" cart.img
        mkfs.fat -F 32 sd.img
        for phase in "$start" repeat upgrade repeat; do
            opts=loop,nosuid,nodev,noexec
            if [[ $phase == repeat ]]; then opts+=,ro; fi
            for vol in cart sd; do mount -t vfat -o "$opts" "$vol.img" "$vol:"; done
            ./test "$rom" "$t/stock" "$phase"
            for vol in cart sd; do
                umount "$vol:"
                fsck.fat -n "$vol.img"
            done
        done
        echo "PASS ${spec%:*} MiB FAT${spec#*:} $start, repeat, simulated upgrade and repeat"
    done
done
