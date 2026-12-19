"""Encode 32x32 source artwork as a tiled DS banner."""
import argparse
import ast
from pathlib import Path
from struct import pack_into

# Transparent, case edge, recess, shell, label, midtone, highlight, white.
PALETTES = {
    "XuluDisk": {".":(0,0,0), "E":(10,11,13), "K":(0,0,1), "D":(2,2,3),
                 "B":(4,4,5), "M":(6,6,7), "G":(5,5,6), "W":(31,31,31),
                 "L":(15,17,19), "S":(23,25,27), "H":(28,29,30)},
    "XuluMenu": {".":(0,0,0), "E":(5,12,21), "K":(1,2,6), "D":(2,5,12),
                 "B":(3,8,17), "M":(4,12,23), "P":(5,15,26), "W":(31,31,31),
                 "L":(10,21,31), "O":(21,12,2), "A":(31,23,6), "H":(31,28,14)},
}


def banner(title, artwork):
    rows = [ast.literal_eval(row) for row in artwork.read_text().splitlines()]
    if len(rows) != 32 or any(len(row) != 32 for row in rows):
        raise ValueError(f"Expected 32 by 32 pixels in {artwork}")
    data = bytearray(0x840)
    data[0] = 1
    colors = PALETTES[title]
    indices = {color: i for i, color in enumerate(colors)}
    for i, (red, green, blue) in enumerate(colors.values()):
        pack_into("<H", data, 0x220+2*i, red | green << 5 | blue << 10)
    for y in range(32):
        for x in range(32):
            tile = (y//8)*4 + x//8
            pos = 0x20 + tile*32 + (y%8)*4 + (x%8)//2
            data[pos] |= indices[rows[y][x]] << (4*(x%2))
    data[0x240:] = title.encode("utf-16le").ljust(256, b"\0")*6
    crc = 0xffff
    for byte in data[0x20:]:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ (0xa001 if crc & 1 else 0)
    pack_into("<H", data, 2, crc)
    return data


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("name", choices=["XuluDisk", "XuluMenu"])
    parser.add_argument("artwork", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.write_bytes(banner(args.name, args.artwork))
