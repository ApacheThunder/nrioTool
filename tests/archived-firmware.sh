#!/bin/sh
# Diagnostic regressions against a local checkout of fire-card-archive.
set -eu
if [ "$#" -lt 1 ] || [ "$#" -gt 2 ]; then
    echo "Usage: $0 /path/to/fire-card-archive [increased-limit.nds]" >&2
    exit 2
fi
if [ "$1" != --legacy ]; then archive=$(cd "$1" && pwd); fi
modified=${2:-}
case "$modified" in ""|/*) ;; *) modified="$PWD/$modified" ;; esac
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
"${HOST_CC:-cc}" -std=c11 -Wall -Wextra -Werror -O2 -ffunction-sections -fdata-sections \
    -Iarm9/source -Itests/mocks/archive tests/archived-firmware.c \
    arm9/source/recovery/archive-safe-mode.c arm9/source/diagnostics/boot-identity.c arm9/source/udisk/menu/udisk-upgrade-check.c arm9/source/dump-cart/srl-dump.c \
    arm9/source/diagnostics/fireline-layout.c arm9/source/recovery/region-recovery.c arm9/source/recovery_nand/restore.c \
    -Wl,--gc-sections -o "$tmp/check"

"$tmp/check" identity
"$tmp/check" dump "$tmp/dump.bin"
if [ "$1" = --legacy ]; then
    while IFS='|' read -r label file; do
        "$tmp/check" legacy "$file" "$label"
    done < "$modified"
    exit 0
fi

firmware() {
    bsdtar -xOf "$archive/$1" "$2" > "$tmp/firmware.nds"
    for map in 8000 40000; do
        "$tmp/check" "$tmp/firmware.nds" "$3" "$4" "$map"
    done
}

fire='DS Fire Link/Firmware/DS_Fire_Link_v1.22c.zip'
firmware "$fire" roms/NAND_8G_256K.nds 'Fire Link 1.22c (8G)' b1440
firmware "$fire" roms/udisk.nds 'Fire Link 1.22c' af640
mk5='NeoFlash/MK5/Firmware/MK5_v1.22f.zip'
firmware "$mk5" roms/NAND_16G_256K.nds 'MK5 1.22f (16G family)' ca240
firmware "$mk5" roms/NAND_8G_256K.nds 'MK5 1.22f (8G family)' ca240
firmware 'DS Linker/Firmware/DSLinker_OS_stable_139_242.rar' udisk.nds 'DS Linker 1.39' 90440
firmware 'N-Card/Firmware/NCard_v1.42_v2.47.zip' udisk.nds 'uDisk 1.42' 90440
firmware 'Ultra N-Card/Ultra_N-Card_v123o.rar' unc_123o_english/udisk/roms/NAND_ENG_123o.nds \
    'Fire Link / Ultra NC 1.23o' 118240

safe() { "$tmp/check" safe "$archive/$1" "$2" "$3"; }
safe 'DS Fire Link/Dumps/4GBit (old revision)/stage2.bin' 'early FL / Linker' dca3e6fc
safe 'DS Fire Link/Dumps/8GBit/stage2.nds' 'Fire Link 8G' 9207ea03
safe 'DS Fire Link/Dumps/16GBit/stage2.nds' 'Fire Link 16G' 08dd4499
safe 'ExpressCard/Dumps/nrio_stage2.nds' 'ExpressCard' 7aa1f862
safe 'NeoFlash/MK5/Dumps/16GBit/stage2.nds' 'MK5 GIGA' 9fd001d3
safe 'NeoFlash/MK5 DX/Dumps/16GBit/stage2.nds' 'MK5 DX' 903b7b00
if [ -n "$modified" ]; then "$tmp/check" safe "$modified" 'modded USB limit' c31cb9f8; fi
