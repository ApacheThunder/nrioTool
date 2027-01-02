#!/usr/bin/env python3
"""Check a matched pair of release builds and create a fresh SD archive."""
import argparse
import hashlib
import posixpath
import re
import runpy
from pathlib import Path
import struct
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED
import zlib

ROOT = Path(__file__).resolve().parents[1]
firmware = runpy.run_path(str(ROOT / "prepare_nitrofs.py"))
check_disk = firmware["check_disk"]


def firmware_path(menu, kind):
    if kind == "development":
        return menu / "XuluDisk.nds"
    if kind == "historical":
        return menu / "data/release/XuluDisk.nds"
    raise ValueError("Unknown firmware selection")


def verify_disk(menu, kind, embedded):
    path = firmware_path(menu, kind)
    image = path.read_bytes()
    check_disk(image)
    historical = hashlib.sha256(image).hexdigest() == firmware["HISTORICAL_SHA256"]
    if historical != (kind == "historical"):
        raise ValueError(f"Wrong firmware type for {kind}: {path}")
    if embedded != image:
        raise ValueError(f"Embedded firmware differs from {path}. Rebuild nrioTool with NRIO_XULUDISK_FILE={path}")
    print(f"Verified {kind} XuluDisk {hashlib.sha256(image).hexdigest()}")


def digest(data):
    return hashlib.sha256(data).hexdigest()


def nitro_files(rom):
    fnt, length, fat, size = struct.unpack_from("<4I", rom, 64)
    offset, index = struct.unpack_from("<IH", rom, fnt)
    pos = fnt + offset
    result = {}
    while pos < fnt + length:
        n = rom[pos]
        pos += 1
        if not n:
            return result
        if n & 128:
            pos += (n & 127) + 2
            continue
        name = rom[pos:pos+n].decode("ascii")
        pos += n
        if name in result or (index+1)*8 > size:
            raise ValueError("invalid NitroFS index")
        start, end = struct.unpack_from("<II", rom, fat + index*8)
        if not 0 < start < end <= len(rom):
            raise ValueError("invalid NitroFS file range")
        result[name] = rom[start:end]
        index += 1
    raise ValueError("unterminated NitroFS directory")


def verify_driver(root, vendor):
    # A forwarding include is valid only if it points to this exact source.
    # Bus timings, read counters and latched faults are role-specific.
    paths = (root / 'tools/shared-driver.txt').read_text().splitlines()
    if not paths or len(set(paths)) != len(paths):
        raise ValueError("Invalid driver manifest")
    for name in paths:
        path = root / name
        expected = vendor / name
        if path.read_bytes() == expected.read_bytes():
            continue
        lines = path.read_text().splitlines()
        if (len(lines)!=2 or not lines[0].startswith('// Shared with') or
                not lines[1].startswith('#include "') or not lines[1].endswith('"') or
                (path.parent / lines[1][10:-1]).resolve() != expected.resolve()):
            raise ValueError(f"Shared driver mismatch in {name}")
    return len(paths)


def verify_links(entries):
    # Check Markdown file links in the actual ZIP layout, including case.
    for name, data in entries.items():
        if not name.endswith('.md'):
            continue
        for target in re.findall(r'\]\(([^) #]+)', data.decode('utf-8')):
            if ':' in target:
                continue
            path = posixpath.normpath(posixpath.join(posixpath.dirname(name), target))
            if path not in entries:
                raise ValueError(f'Missing packaged link in {name}: {target}')


def package(menu, output, kind="development"):
    vendor = ROOT / "XuluMenu"
    common = verify_driver(ROOT, vendor)
    shared = ["arm9/source/native/bank-patch.c", "arm9/source/native/bank-resources.inc", "data/apfix.pck", "tools/build-apfix.py", "arm9/source/ui-compact.h", "third_party/nds-bootstrap/LICENSE", "common/retail-nand.h", "common/twl-native-boot.h", "common/ar.h", "bootloader/load.ld", "bootloader/source/boot.c", "bootloader/source/retail_map.h",
              "arm9/source/native/save-types.inc", "arm9/source/cheats.c", "arm9/source/iconTitle.cpp", "arm9/source/display-init.c", "arm9/source/native/compact-save.inc", "cheats/runtime.c", "arm9/source/native/sdk5-layout.h",
              "arm9/source/dsi-content.h", "arm9/source/startup-review.h", "arm9/source/native/irai-stage.h", "arm9/source/native/compact-native.h",
              "arm9/source/native/compact-native.inc", "xmenu.dat", "xulumenu.dsi"]
    for pattern in ("dual/*", "arm9/source/native/b7*", "arm9/nrio-driver/**/*"):
        shared += [p.relative_to(vendor) for p in vendor.glob(pattern) if p.is_file()
                   and p.suffix in {".c", ".h", ".s", ".ld", ".inc"}]
    for path in shared:
        if (menu / path).read_bytes() != (vendor / path).read_bytes():
            raise ValueError(f"XuluMenu mismatch in {path}")
    for tree in (menu, vendor):
        for name in (tree / 'arm9/nrio-driver').rglob('*'):
            if name.suffix in ('.c','.h') and name.relative_to(tree) not in shared:
                raise ValueError(f"Unpaired driver file {name}")
    app = (ROOT / "nrioTool.nds").read_bytes()
    files = nitro_files(app)
    for name in ("xmenu.dat", "xulumenu.dsi"):
        if files[name] != (menu / name).read_bytes():
            raise ValueError(f"rebuild nrioTool with current {name}")
    if "XuluDisk-063.nds" not in files:
        raise ValueError("Rebuild nrioTool with NRIO_XULUDISK_FILE set to the standalone XuluDisk.nds")
    disk = files["XuluDisk-063.nds"]
    verify_disk(menu, kind, disk)
    gm9 = (ROOT / "nrioFiles/GM9Nrio.nds").read_bytes()
    packed = files["GM9Nrio.z"]
    header = struct.pack("<8sII", b"NRIOGM01", len(gm9), zlib.crc32(gm9))
    if packed[:16] != header or zlib.decompress(packed[16:]) != gm9:
        raise ValueError("GM9Nrio mismatch")
    entries = {"SD/nrioTool.nds":app, "SD/xulumenu.dsi":files["xulumenu.dsi"],
               "SD/nrioFiles/XuluDisk.nds":disk, "SD/nrioFiles/GM9Nrio.nds":gm9}
    docs = {"LICENSE-XuluMenu.txt":menu/"LICENSE", "LICENSE-nrioTool.txt":ROOT/"LICENSE",
            "USB-MOUNT-LICENSES.txt":ROOT/"USB-MOUNT-LICENSES.txt",
            "save-banks.md":ROOT/"docs/save-banks.md",
            "library-checks.md":ROOT/"docs/library-checks.md"}
    docs["LICENSE-nds-bootstrap.txt"] = menu / "third_party/nds-bootstrap/LICENSE"
    docs["filesystem-check.md"] = ROOT / "docs/filesystem-check.md"
    docs["OFL.txt"] = menu / "assets/fonts/OFL.txt"
    docs["firmware-build.md"] = menu / "tools/firmware/README.md"
    docs["dual-replay.md"] = menu / "dual/REPLAY.md"
    for name in ("save-recovery.md", "xmenu-colors.md", "recovery-review.md", "data-overlays.md", "nand-saves.md", "dual-map.md", "native-retail.md", "cheats.md", "banked-ecc.md", "browser-plus.md", "bridge.md"):
        docs[name] = menu / "docs" / name
    for name, path in docs.items():
        entries["SD/nrioFiles/docs/"+name] = path.read_bytes()
    # The SD kit keeps guides and notices together, unlike the source tree.
    folder = "SD/nrioFiles/docs/"
    for name, old, new in (
        ("bridge.md", "../README.md#install", "https://github.com/ApacheThunder/XuluMenu#install"),
        ("bridge.md", "../USB-MOUNT-LICENSES.txt", "USB-MOUNT-LICENSES.txt"),
        ("bridge.md", "../tools/firmware/README.md", "firmware-build.md"),
        ("dual-map.md", "../dual/REPLAY.md", "dual-replay.md"),
        ("save-banks.md", "../README.md#read-only-save-snapshots", "save-recovery.md"),
    ):
        key = folder + name
        entries[key] = entries[key].replace(old.encode(), new.encode())
    verify_links(entries)
    entries["SHA256SUMS"] = "".join(f"{digest(data)}  {name}\n"
                                     for name, data in sorted(entries.items())).encode()
    with ZipFile(output, "x") as archive:
        for name, data in sorted(entries.items()):
            archive.writestr(ZipInfo(name), data, compress_type=ZIP_DEFLATED)
    with ZipFile(output) as archive:
        if any(archive.read(k) != v for k,v in entries.items()):
            raise ValueError("archive readback failed")
    print(f"Verified {common} driver pairs, {len(shared)} shared files, NitroFS and {len(entries)} archive members")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("menu", type=Path, help="built standalone XuluMenu checkout")
    parser.add_argument("output", type=Path, help="new archive path")
    parser.add_argument("--firmware", choices=("development", "historical"), default="development")
    args = parser.parse_args()
    package(args.menu, args.output, args.firmware)
