#!/usr/bin/env python3
"""Check the release images and both embedded loaders after make."""
from pathlib import Path
from struct import unpack_from

ROOT = Path(__file__).resolve().parents[1]
MAGIC = b" Chishm\0"
RESERVATION = 0x4000

def header(image, offset):
    assert image[offset + 4:offset + 12] == MAGIC
    assert image[offset + 13] == image[offset + 15] == 14
    return unpack_from("<8I", image, offset + 0x40)

def rom(path):
    data = (ROOT / path).read_bytes()
    offset, _, load, size = unpack_from("<4I", data, 0x20)
    dldi = data.index(bytes.fromhex("eda58dbf") + MAGIC, offset, offset + size)
    base, end, *_, bss_end = header(data, dldi)
    assert data[dldi + 0x60:dldi + 0x64] == b"NRIO"
    assert base == load + dldi - offset
    assert base < end <= bss_end <= base + RESERVATION
    assert dldi + RESERVATION <= offset + size

def stub(path):
    data = (ROOT / path).read_bytes()
    identifier = data.index(bytes.fromhex("eea58dbf") + MAGIC)
    base, end, *_ = header(data, identifier)
    assert end - base == RESERVATION
    assert data[identifier + 0x60:identifier + 0x64] == b"DLDI"
    assert identifier + RESERVATION <= len(data)

for name in ("nrioTool.nds", "XuluMenu/xBootStrap.nds", "XuluMenu/nrio-autoboot.nds"):
    rom(name)
for name in ("data/load.bin", "XuluMenu/data/load.bin"):
    stub(name)
print("All three ROMs and both loader stubs reserve 16 KiB for DLDI.")
