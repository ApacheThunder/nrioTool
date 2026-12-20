#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
if [[ $(readlink /proc/self/ns/mnt) == "$(readlink /proc/1/ns/mnt)" ]]; then
    echo "Run with unshare -m --propagation private bash tests/copy-run/fat.sh" >&2
    exit 1
fi
t=$(mktemp -d)
cleanup() {
    cd /
    if mountpoint -q "$t/sd:"; then umount "$t/sd:" || return 1; fi
    rm -rf -- "$t"
}
trap cleanup EXIT
cc -std=gnu11 -Iarm9/source -O2 -Wall -Wextra -Werror tests/copy-run/main.c -o "$t/test"
cd "$t"
mkdir sd:
truncate -s 128M sd.img
mkfs.fat -F 32 sd.img
mount -t vfat -o loop,nosuid,nodev,noexec sd.img sd:
./test
./test
umount sd:
fsck.fat -n sd.img
mount -t vfat -o loop,nosuid,nodev,noexec,ro sd.img sd:
for i in sd:/COPY00{0,1}; do
    cmp "$i/INPUT.BIN" "$i/OUTPUT.BIN"
    test "$(grep -c '^PASS' "$i/REPORT.TXT")" = 7
    test "$(ls -A "$i" | wc -l)" = 3
done
cat sd:/COPY001/REPORT.TXT
