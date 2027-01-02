#!/usr/bin/env python3
"""Stage NitroFS with a compressed GodMode9Nrio launch payload."""

import argparse
import hashlib
import os
from pathlib import Path
import shutil
from struct import pack, unpack_from
import zlib


def pack_gm9(raw):
    if not 512 <= len(raw) < 0x200000:
        raise ValueError("Unexpected GodMode9Nrio size.")
    return b"NRIOGM01" + pack("<2I", len(raw), zlib.crc32(raw)) + zlib.compress(raw, 9)


HISTORICAL_SHA256 = "cc2e50b2d88c00cb86310b288a1c3cca95215d9a631c9fcda33a2e40c1560b30"


def check_disk(image):
    if hashlib.sha256(image).hexdigest() == HISTORICAL_SHA256:
        return
    if not (512 <= len(image) <= 0xc0000 and image[0x12] == 0 and
            unpack_from("<II", image, 0x80) == (len(image), 512) and
            image[0x170:0x17c] == b"XULUDISK" + pack("<I", 1)):
        raise ValueError("Expected XuluDisk firmware. Rebuild XuluDisk.nds with the latest XuluMenu Makefile.")
    data = image[:0x17c] + image[0x180:]
    if zlib.crc32(data.ljust(0xc0000 - 4, b"\xff")) != unpack_from("<I", image, 0x17c)[0]:
        raise ValueError("XuluDisk checksum mismatch. Rebuild XuluDisk.nds.")


def stage(root):
    source, output = root / "nrioFiles", root / "build" / "nitrofs"
    if output.is_symlink() or output.parent.is_symlink():
        raise ValueError("NitroFS staging must be a local build directory.")
    # Never distribute recovery sessions or individual cart backups.
    for item in source.rglob("*"):
        if item.name.lower() in {"sunnystock.bin", "blocks.bin", "nrio_data.bin", "xmenu.bak"}:
            raise ValueError("Remove private cart backups from the distribution folder.")
    payload = (source / "GM9Nrio.nds").read_bytes()
    packed = pack_gm9(payload)
    if output.exists():
        shutil.rmtree(output)
    shutil.copytree(source, output, ignore=lambda folder, names:
                    {n for n in names if n.lower() in ("xulumenu.nds", "xulumenu.bin", "udisk-replacement.nds", "udisk-bridge.nds", "xuludisk-051.nds", "xuludisk-052.nds", "xuludisk-053.nds", "xuludisk-054.nds", "xuludisk-055.nds", "xuludisk-060.nds", "xuludisk-061.nds", "xuludisk-062.nds", "xuludisk-063.nds")
                     or (Path(folder) == source and n == "GM9Nrio.nds")})
    (output / "GM9Nrio.z").write_bytes(packed)
    # Accept the original release or a self-checked XuluDisk build.
    disk = os.environ.get("NRIO_XULUDISK_FILE")
    if disk:
        image = Path(disk).read_bytes()
        check_disk(image)
        (output / "XuluDisk-063.nds").write_bytes(image)
    for name in ("xulumenu.dsi", "xmenu.dat"):
        shutil.copyfile(root / "XuluMenu" / name, output / name)
    print(f"GodMode9Nrio: {len(payload):,} → {len(packed):,} bytes")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("checkout", type=Path)
    stage(parser.parse_args().checkout.resolve())
