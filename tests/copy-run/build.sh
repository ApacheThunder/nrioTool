#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
flags=(-std=gnu11 -Os -Wall -Wextra -Werror -Iarm9/source -ffunction-sections -fdata-sections -Wl,--gc-sections)
cc "${flags[@]}" -fsanitize=address,undefined -no-pie tests/copy-run/main.c -o "$tmp/test"
mkdir -p "$tmp/sd:/COPY000"
echo preserve > "$tmp/sd:/COPY000/INPUT.BIN"
(cd "$tmp"; ./test; grep -qx preserve sd:/COPY000/INPUT.BIN
 cmp sd:/COPY001/{INPUT,OUTPUT}.BIN
 test "$(grep -c '^PASS' sd:/COPY001/REPORT.TXT)" = 7)
if [[ ${1:-} == --host ]]; then exit; fi
export PATH=$DEVKITARM/bin:$PATH
lib=${LIBNDS:-$DEVKITPRO/libnds}
flags+=(-I"$lib/include" -L"$lib/lib" -mthumb -mthumb-interwork)
arm-none-eabi-gcc "${flags[@]}" -DARM7 -mcpu=arm7tdmi -specs=ds_arm7.specs tests/copy-run/arm7.c -lnds7 -o "$tmp/arm7.elf"
arm-none-eabi-gcc "${flags[@]}" -DARM9 -mcpu=arm946e-s -specs=ds_arm9.specs tests/copy-run/main.c -lfat -lnds9 -o "$tmp/arm9.elf"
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
b[0x240:]=("CopyRun - SD only".encode('utf-16le').ljust(256,b'\0'))*6
crc=65535
for v in b[0x20:]:
    crc ^= v
    for _ in range(8): crc=(crc>>1)^(0xa001 if crc&1 else 0)
pack_into('<H',b,2,crc)
Path(sys.argv[2]).write_bytes(b)
PY
ndstool -c "$tmp/CopyRun.nds" -7 "$tmp/arm7.elf" -9 "$tmp/arm9.elf" -t "$tmp/banner.bin" -g '####' 01 COPYRUN -u 00030004 -z 80040000 -a 00000138 -p 0001
cp "$tmp/CopyRun.nds" "${1:-CopyRun.nds}"
