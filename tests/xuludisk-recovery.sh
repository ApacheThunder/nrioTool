#!/bin/sh
# Local files only. Supply nrioTool.nds for the full restore and fault matrix.
# Set NRIO_TEST_DSI=1 to exercise the DSi safe-mode requirement.
set -eu
if [ "$#" -eq 2 ] && [ "$1" = --bundled ]; then
    bundle=$(realpath "$2")
elif [ "$#" -lt 2 ] || [ "$#" -gt 4 ]; then
    echo "Usage: $0 safe-replacement.nds XuluDisk.nds [nrioTool.nds [previous-XuluDisk.nds]]" >&2
    echo "       $0 --bundled nrioTool.nds" >&2
    exit 2
else
    safe=$(realpath "$1")
    disk=$(realpath "$2")
fi
if [ "$#" -ge 3 ]; then bundle=$(realpath "$3"); fi
if [ "$#" = 4 ]; then prior=$(realpath "$4"); fi
mode=
case "${NRIO_TEST_DSI:-0}" in
    0) ;;
    1) mode=-DNRIO_TEST_DSI ;;
    *) exit 2 ;;
esac
if [ -n "${NRIO_SHORT_MENU:-}" ]; then capture_short=$(realpath "$NRIO_SHORT_MENU"); fi
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
"${HOST_CC:-cc}" $mode -DNRIO_TEST_DISK_PANEL -std=c11 -O2 -Wall -Wextra -Werror -ffunction-sections -fdata-sections \
    -Iarm9/source -Itests/mocks/archive tests/direct-boot-conversion.c \
    arm9/source/recovery/archive-safe-mode.c arm9/source/recovery/region-recovery.c \
    arm9/source/recovery/session-undo.c arm9/source/diagnostics/boot-identity.c \
    arm9/source/diagnostics/fireline-layout.c arm9/source/udisk/updater.c \
    arm9/source/udisk/menu/udisk-upgrade-check.c arm9/source/dump-cart/srl-dump.c \
    arm9/source/recovery_nand/restore.c -Wl,--gc-sections -o "$tmp/check"
conversion_tests="$PWD/tests/bundled-conversion.py"
if [ "$1" = --bundled ]; then
    python3 "$conversion_tests" "$bundle" "$tmp/check"
    exit 0
fi
if [ -n "${NRIO_WIDE_MENU:-}" ]; then
    wide=$(realpath "$NRIO_WIDE_MENU")
    (cd "$tmp" && ./check --wide "$wide" "$disk")
fi
if [ -n "${NRIO_FPGA_BLOCK0:-}" ]; then
    python3 tests/fpga-block0.py "$NRIO_FPGA_BLOCK0" "$tmp/check" "${NRIO_UNIVERSAL_ROM:?Supply the universal safe-mode image}"
fi
if [ -n "${NRIO_LINKER_CAPTURE:-}" ]; then
    linker=$(realpath "$NRIO_LINKER_CAPTURE")
    (cd "$tmp" && ./check --linker "$linker" "$disk")
fi
report_tests="$PWD/tests/region-report.py"
report_tool="$PWD/tools/region_report.py"
if [ -n "${NRIO_ARCHIVE:-}" ]; then
    dumps=$(realpath "$NRIO_ARCHIVE/DS Fire Link/Dumps")
    (cd "$tmp" && ./check --map-variants "$safe" "$disk" "$dumps/16GBit/nrio_data.bin" "$dumps/8GBit/nrio_data.bin")
fi
if [ -n "${NRIO_SUNNY_CAPTURE:-}" ]; then
    capture=$(realpath "$NRIO_SUNNY_CAPTURE")
    mkdir -p "$tmp/recovery/manager"
    cp "${NRIO_SUNNY_REPLACEMENT:-$safe}" "$tmp/recovery/replacement.nds"
    cp "$capture/blocks.bin" "$tmp/recovery/blocks.bin"
    unzip -p "$capture/block0-000.zip" spare.bin > "$tmp/recovery/spare"
    (cd "$tmp/recovery" && ../check --sunny-recovery "$capture/nrio_data.bin" "$disk")
fi
if [ -n "${NRIO_SUNNY_MAIN:-}" ]; then
    sunny=$(realpath "$NRIO_SUNNY_MAIN")
    (cd "$tmp" && ./check --sunny-review "$sunny" > sunny.log)
    grep -q 'Stock uDisk 1.45' "$tmp/sunny.log"
    grep -q 'Unknown. No changes.' "$tmp/sunny.log"
    echo "PASS Sunny Flash read-only replay"
fi
cd "$tmp"

if [ "$#" -ge 3 ]; then
    python3 - "$bundle" <<'PYTHON'
from pathlib import Path
import struct, sys, zlib

rom = Path(sys.argv[1]).read_bytes()
bundle = rom[rom.rindex(b"NRIOSD01"):]
output = bytearray()
for pos, length, size, crc in struct.iter_unpack("<4I", bundle[12:108]):
    data = zlib.decompress(bundle[pos:pos+length])
    assert len(data) == size == 0x20000 and zlib.crc32(data) == crc
    output.extend(data)
assert zlib.crc32(output) == 0x3dbef02e
Path("stock.bin").write_bytes(output)
PYTHON
    python3 "$conversion_tests" "$bundle" "$tmp/check" > conversion.log
    grep "^PASS universal" conversion.log
    ./check --manual "$safe" "$disk"
    mkdir synthetic-short
    (cd synthetic-short && ../check --synthetic-short-menu "$safe" "$disk" ../stock.bin)
    if [ -n "${capture_short:-}" ]; then
        mkdir captured-short
        (cd captured-short && ../check --short-menu "$capture_short" "$disk" ../stock.bin)
    fi
    ./check --xuludisk "$safe" "$disk" stock.bin
    test "$(grep -cF 'Cannot read uDisk layout.' replay/ADVANCED.TXT)" -eq 2
    test "$(grep -cF 'Source firmware changed.' replay/ADVANCED.TXT)" -eq 8
    if [ "${NRIO_TEST_MANAGER:-0}" = 1 ]; then
        if [ "$#" = 4 ]; then
            mkdir upgrade
            (cd upgrade && ../check --disk-manager "$safe" "$disk" ../stock.bin "$prior" >upgrade.log)
            test "$(grep -Ec 'Wrong XuluDisk build[.]|Need a compact ROM whose file' upgrade/upgrade.log)" -eq 2
            test "$(grep -cF 'Review passed.' upgrade/upgrade.log)" -eq 2
            test "$(grep -cF 'Already installed. Verified.' upgrade/upgrade.log)" -eq 2
            grep '^PASS' upgrade/upgrade.log
            for session in upgrade/manager/region-000 upgrade/manager/region-001; do
                python3 -B "$report_tool" "$session" --previous-udisk "$prior" >"$session/review.txt"
                grep -qF 'Session reports final verification passed.' "$session/review.txt"
                grep -qF 'Previous firmware matched' "$session/review.txt"
                if python3 -B "$report_tool" "$session" --previous-udisk "$disk" > /dev/null 2>&1; then
                    echo "Accepted target as previous firmware" >&2
                    exit 1
                fi
            done
            echo 'PASS previous release and map verified on both geometries, wrong image rejected'
        fi
        ./check --disk-manager "$safe" "$disk" stock.bin >manager.log
        test "$(grep -cF 'Safe mode kept. No writes.' manager.log)" -eq 2
        test "$(grep -cF 'Already installed. Verified.' manager.log)" -eq 2
        awk '/^[0-9]+\/[0-9]+ (Firmware|Boot map) / {
            if (length($0) >= 32) exit 1
            if ($1 == "4/4" && $2 == "Boot") four++
            if ($1 == "7/7" && $2 == "Boot") seven++
        } END { if (!four || !seven) exit 1 }' manager.log
        test "$(grep -cF 'XuluDisk file changed or' manager.log)" -eq 22
        python3 -B "$report_tests" manager.log
        grep '^PASS' manager.log
    fi
    ./check --stock-repair "$safe" stock.bin
    test "$(grep -cF 'Block backup did not verify.' stock/ADVANCED.TXT)" -eq 2
else
    ./check --xuludisk "$safe" "$disk"
fi
