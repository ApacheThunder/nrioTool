#!/usr/bin/env python3
"""Exercise the forwarder's routing with a mocked chainloader and built ROMs."""
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
from zipfile import ZipFile
import zlib

ROOT = Path(__file__).resolve().parents[1]
FORWARDER = ROOT / "XuluMenu/nrio-autoboot.nds"
SOURCE = ROOT / "XuluMenu/arm9/source"

with tempfile.TemporaryDirectory() as tempdir:
    temp = Path(tempdir)
    (temp / "nds.h").write_text("#include <stdint.h>\ntypedef uint32_t u32;\n")
    (temp / "check.c").write_text(r'''
#include "autoboot.h"
#include "nds.h"
#include "nds_loader_arm9.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
eRunNdsRetCode runNdsFile(const char *file, int argc, const char **argv)
{
    assert(argc == 1 && !strcmp(argv[0], file));
    puts(file);
    if (getenv("MOCK_BOOT_OK")) exit(0);
    return RUN_NDS_STAT_FAILED;
}
int main(int argc, char **argv)
{
    (void)argv;
    nrio_autoboot_launch(argc > 1);
}
''')
    subprocess.run(["cc", "-Wall", "-Wextra", "-Werror", "-DNRIO_AUTOBOOT",
                    "-I", str(temp), "-I", str(SOURCE), str(temp / "check.c"),
                    str(SOURCE / "autoboot.c"), "-o", str(temp / "check")], check=True)
    fat = temp / "fat:"
    fat.mkdir()
    boot = fat / "boot.nds"
    menu = fat / "xmenu.dat"
    with ZipFile(ROOT / "assets/starter.zip") as starter:
        menu.write_bytes(starter.read("xmenu.dat"))

    def check(expected, skip=False, accepted=False):
        result = subprocess.check_output([str(temp / "check")] + (["skip"] if skip else []),
                                         cwd=temp, text=True,
                                         env={"MOCK_BOOT_OK": "1"} if accepted else None)
        assert result.splitlines() == expected, result

    # Another valid non-forwarder homebrew image, normally supplied by the user.
    shutil.copyfile(ROOT / "XuluMenu/xBootStrap.nds", boot)
    check(["fat:/boot.nds"], accepted=True)
    check(["fat:/boot.nds", "fat:/xmenu.dat"])
    check(["fat:/xmenu.dat"], skip=True)
    boot.unlink()
    check(["fat:/xmenu.dat"])
    boot.write_bytes(b"bad header".ljust(0x200, b"\0"))
    check(["fat:/xmenu.dat"])
    shutil.copyfile(FORWARDER, boot)
    check(["fat:/xmenu.dat"])
    menu.unlink()
    check([])
    check([], skip=True)

bundle = (ROOT / "data/nrio_bundle.bin").read_bytes()
count, = struct.unpack_from("<I", bundle, 8)
offset, clen, rlen, crc = struct.unpack_from("<4I", bundle, 12 + 16 * (count - 1))
rom = zlib.decompress(bundle[offset:offset + clen])
assert len(rom) == rlen and zlib.crc32(rom) == crc and rom == FORWARDER.read_bytes()
assert bundle in (ROOT / "nrioTool.nds").read_bytes()
dldi = rom.index(b"\xed\xa5\x8d\xbf Chishm\0")
assert rom[dldi + 0xd] == 14 and rom[dldi + 0x60:dldi + 0x64] == b"NRIO"
base, data_end, *_, bss_end = struct.unpack_from("<8I", rom, dldi + 0x40)
arm9_offset, _, arm9_load, arm9_size = struct.unpack_from("<4I", rom, 0x20)
assert base == arm9_load + dldi - arm9_offset
assert base <= data_end <= bss_end <= base + (1 << 14)
assert dldi + (1 << 14) <= arm9_offset + arm9_size
print("Forwarder launch order, B, missing/invalid ROMs, self detection and embedded 16 KiB DLDI passed.")
