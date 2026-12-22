#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
cleanup() {
    for volume in "$tmp"/FAT*/test:; do
        if mountpoint -q "$volume"; then umount "$volume" || return 1; fi
    done
    rm -rf "$tmp"
}
trap cleanup EXIT
python3 tests/menu-run/fixtures.py "$tmp"
flags=(-Os -Wall -Wextra -Werror -I"$tmp" -Iarm9/source -ffunction-sections -fdata-sections -Wl,--gc-sections)
io=arm9/source/udisk/menu/udisk-setup-io.c
src=tests/menu-run/main.cpp
gcc "${flags[@]}" -fsanitize=address,undefined -c "$io" -o "$tmp/io.o"
g++ "${flags[@]}" -std=gnu++17 -fsanitize=address,undefined -no-pie "$src" "$tmp/io.o" -o "$tmp/test"
(cd "$tmp"; unset MENURUN_FAT; ./test; for image in FAT*/*.fat; do fsck.fat -n "$image"; done)
if [[ ${1:-} == --fat ]]; then
    [[ $(readlink /proc/self/ns/mnt) != "$(readlink /proc/1/ns/mnt)" ]] || exit 1
    for image in "$tmp"/FAT*/*.fat; do
        mount -t vfat -o loop,nodev,nosuid,noexec "$image" "${image%/*}/test:"
    done
    (cd "$tmp"; MENURUN_FAT=1 ./test)
    for image in "$tmp"/FAT*/*.fat; do
        umount "${image%/*}/test:"
        fsck.fat -n "$image"
    done
    exit
fi
if [[ ${1:-} == --host ]];then exit;fi
export PATH=$DEVKITARM/bin:$PATH
lib=${LIBNDS:-$DEVKITPRO/libnds}
flags+=(-isystem "$lib/include" -L"$lib/lib" -mthumb -mthumb-interwork)
arm-none-eabi-gcc "${flags[@]}" -DARM7 -mcpu=arm7tdmi -specs=ds_arm7.specs tests/copy-run/arm7.c -lnds7 -o "$tmp/arm7.elf"
flags+=(-DARM9 -mcpu=arm946e-s)
arm-none-eabi-gcc "${flags[@]}" -c "$io" -o "$tmp/io.o"
arm-none-eabi-g++ "${flags[@]}" -std=gnu++17 -fno-exceptions -fno-rtti -specs=ds_arm9.specs "$src" "$tmp/io.o" -lfat -lnds9 -o "$tmp/arm9.elf"
arm-none-eabi-nm "$tmp/arm9.elf" > "$tmp/symbols"
if grep -Eq ' (DLDI_Startup|DLDI_WriteSectors|nrio_erase_nand_block|nrio_write_nand_sector_raw|fatInitDefault|xulu_mount_twl_cart)$' "$tmp/symbols";then
    echo "Unexpected cart backend" >&2; exit 1
fi
python3 - XuluMenu/nrio-banner.bin "$tmp/banner.bin" <<'PY'
from pathlib import Path
from struct import pack_into
import sys
p=Path(sys.argv[1]);b=bytearray(p.read_bytes())
assert len(b)==0x840
b[0x240:]=("MenuRun - RAM test".encode('utf-16le').ljust(256,b'\0'))*6
crc=65535
for v in b[0x20:]:
    crc ^= v
    for _ in range(8): crc=(crc>>1)^(0xa001 if crc&1 else 0)
pack_into('<H',b,2,crc)
Path(sys.argv[2]).write_bytes(b)
PY
ndstool -c "$tmp/MenuRun.nds" -7 "$tmp/arm7.elf" -9 "$tmp/arm9.elf" -t "$tmp/banner.bin" -g '####' 01 MENURUN -u 00030004 -z 80040000 -a 00000138 -p 0001
cp "$tmp/MenuRun.nds" "${1:-MenuRun.nds}"
