#!/usr/bin/env python3
"""Repack an existing Nintendo LZ10 payload as length-prefixed zlib data."""
import argparse
from pathlib import Path
import struct
import zlib


def decode_lz10(data):
    if len(data) < 4 or data[0] != 0x10:
        raise ValueError("expected an LZ10 header")
    length = int.from_bytes(data[1:4], "little")
    if not 0x200 <= length <= 0x100000:
        raise ValueError("recovery image does not fit the staging area")
    offset = 4
    result = bytearray()
    while len(result) < length:
        flags = data[offset]
        offset += 1
        for mask in (128, 64, 32, 16, 8, 4, 2, 1):
            first = data[offset]
            offset += 1
            if flags & mask:
                back = ((first & 15) << 8 | data[offset]) + 1
                offset += 1
                count = (first >> 4) + 3
                if back > len(result):
                    raise ValueError("LZ10 match precedes the image")
                if len(result) + count > length:
                    raise ValueError("LZ10 match exceeds the image")
                for _ in range(count):
                    result.append(result[-back])
            else:
                result.append(first)
            if len(result) == length:
                break
    return bytes(result)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        original = decode_lz10(args.input.read_bytes())
    except (IndexError, ValueError) as exc:
        parser.error(f"{args.input}: malformed LZ10 payload ({exc})")
    # Different DEFLATE block boundaries can save a sector in the compact
    # build. All candidates use the same zlib stream format on the DS.
    encoder = zlib.compressobj(level=9, memLevel=7)
    candidate = encoder.compress(original) + encoder.flush()
    # Restart the Huffman tables at 24 KiB boundaries without losing the
    # compression history. Keep the smallest stream for each payload.
    choices = [zlib.compress(original, 9), candidate]
    for memory in (7, 8):
        encoder = zlib.compressobj(level=9, memLevel=memory)
        chunks = []
        for start in range(0, len(original), 24576):
            chunks.append(encoder.compress(original[start:start+24576]))
            chunks.append(encoder.flush(zlib.Z_BLOCK))
        choices.append(b"".join(chunks) + encoder.flush())
    packed = min(choices, key=len)
    if zlib.decompress(packed) != original:
        parser.error("recovery payload did not round-trip")
    args.output.write_bytes(struct.pack("<I", len(original)) + packed)


if __name__ == "__main__":
    main()
