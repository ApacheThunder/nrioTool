#!/usr/bin/env python3
"""Stage NitroFS with a compressed GodMode9Nrio launch payload."""

import argparse
import hashlib
import os
from pathlib import Path
import shutil
from struct import pack
import zlib


def pack_gm9(raw):
    if not 512 <= len(raw) < 0x200000:
        raise ValueError("Unexpected GodMode9Nrio size.")
    return b"NRIOGM01" + pack("<2I", len(raw), zlib.crc32(raw)) + zlib.compress(raw, 9)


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
    # Only stage the tested release. Never bundle a cart backup as firmware.
    disk = os.environ.get("NRIO_XULUDISK_FILE")
    if disk:
        image = Path(disk).read_bytes()
        if hashlib.sha256(image).hexdigest() != "cc2e50b2d88c00cb86310b288a1c3cca95215d9a631c9fcda33a2e40c1560b30":
            raise ValueError("Expected the approved XuluDisk 0.6.3 image")
        (output / "XuluDisk-063.nds").write_bytes(image)
    for name in ("xulumenu.dsi", "xmenu.dat"):
        shutil.copyfile(root / "XuluMenu" / name, output / name)
    print(f"GodMode9Nrio: {len(payload):,} → {len(packed):,} bytes")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("checkout", type=Path)
    stage(parser.parse_args().checkout.resolve())
