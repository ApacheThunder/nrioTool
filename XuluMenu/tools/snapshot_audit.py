#!/usr/bin/env python3
"""Read-only analysis of nrioTool SNAP folders and earlier DiaSnap captures."""
import argparse
import struct
from pathlib import Path

from pair_audit import HALF, SIZE, city, diamond, owner


def read(folder, name, limit=SIZE):
    path = folder / name
    if not path.is_file():
        return b""
    with path.open("rb") as f:
        data = f.read(limit + 1)
    if len(data) > limit:
        raise ValueError(f"{name} exceeds {limit} bytes")
    return data


def diamond_info(buf):
    """Return only general records with valid footers, checksums and play times."""
    if len(buf) not in (HALF, SIZE):
        return []
    checks = diamond(buf.ljust(SIZE, b"\xff"))
    slots = []
    for base in range(0, len(buf), HALF):
        if checks[f"{base:05X} general"] != "match":
            continue
        major, minor = struct.unpack_from("<II", buf, base + 0xC100 - 20)
        h, m, s = struct.unpack_from("<HBB", buf, base + 0x86)
        if m >= 60 or s >= 60:
            continue
        trainer = buf[base+0x64:base+0x78]
        if trainer in (bytes(20), b"\xff"*20):
            continue
        slots.append((trainer, major, minor, h*3600 + m*60 + s))
    return slots


def compare_diamond(disk, ram):
    slots, current = diamond_info(disk), diamond_info(ram)
    if not slots or not current:
        return "No valid comparable general records."
    who, major, minor, seconds = current[0]
    if any(slot[0] != who for slot in slots):
        return "Trainer identity differs. Keep separate."
    if ram in (disk[:HALF], disk[HALF:]):
        return "SRAM matches an existing disk half."
    if all(major == a and minor > b and seconds > t for _, a, b, t in slots):
        return "Possible newer SRAM progress. Review before recovery."
    return "Freshness unresolved. Preserve all copies."


def audit(folder, game=None):
    report = read(folder, "REPORT.TXT", 65536).decode(errors="replace").splitlines()
    if not report:
        raise ValueError("Missing or empty REPORT.TXT")
    journal = owner(read(folder, "LASTSAVE.SDB"))
    overlay = read(folder, "SYSTEM.SDB", HALF)
    code = overlay[12:16]
    expected = {"BADAE.SAV": "diamond", "BYC2P.SAV": "city"}.get(journal)
    print("Pending record", journal or "unconfirmed")
    if "Incomplete 1" in report:
        print("Incomplete capture. Do not restore.")
    if expected and game and game != expected:
        raise ValueError("Selected game conflicts with pending record")
    game = game or expected
    if "Verified overlay 1" in report and len(overlay)==HALF and expected:
        if code != {"diamond":b"ADAE","city":b"YC2P"}[expected]:
            raise ValueError("Overlay title conflicts with pending record")
        print("Reported overlay agrees with title")
    else:
        print("Ownership not independently confirmed by the overlay")
    copies = {}
    for part in ("LOW", "HIGH", "SRAM"):
        first, second = (read(folder, part+suffix+".BIN", HALF) for suffix in ("0","1"))
        if len(first) != HALF or first != second:
            raise ValueError(f"{part} missing, truncated or unstable")
        copies[part] = first
    print("Both reads agree for all three memory regions")
    disk, ram = read(folder, "SAVE00.BIN"), copies["SRAM"]
    if len(disk)==SIZE:
        print("Disk matches joined banks", disk == copies["LOW"]+copies["HIGH"])
    for name in ("SAVE00.BIN", "SAVE01.BIN", "EXPORT.SAV", "SRAM0.BIN"):
        buf = read(folder, name)
        if not buf:
            continue
        print(name, len(buf), "bytes")
        if len(buf)==SIZE and game:
            print(" ", diamond(buf) if game=="diamond" else city(buf))
        if game=="diamond":
            for _, major, minor, sec in diamond_info(buf):
                print(f"  General {major}/{minor}   {sec//3600}:{sec//60%60:02}:{sec%60:02} played")
    if game=="diamond" and len(disk)==SIZE:
        print(compare_diamond(disk, ram))
    if not game:
        print("Use --game diamond or --game city for a known comparison file.")
    print("Diagnostic only. No files selected for restore.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--game", choices=["diamond","city"])
    args = parser.parse_args()
    try:
        audit(args.folder, args.game)
    except (OSError, ValueError) as error:
        parser.exit(1, f"Stopped. {error}\n")
