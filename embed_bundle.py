"""Build the RAM-resident nrioTool assets without requiring NitroFS images."""
from hashlib import sha256
from pathlib import Path
from struct import pack, unpack_from
import sys
from zipfile import ZipFile
import zlib

STARTER_SHA = "1f4b2d7ac49a9c888b9e1984128e59bb1f30df5dfa3f61b1fefd1ccf8e2e0d55"
RUNTIME_SHA = "9c83cfa1bbfb9b928ccabc4403144480ba1428a80d069908f76fd3d56a49c686"


STARTER_FILES = (
    "xmenu.dat", "DSYSTEM/C_FILE.BMP", "DSYSTEM/DESKTOP.BMP",
    "DSYSTEM/GLOBAL.INI", "DSYSTEM/SAVETYPE.SDB",
)


# Match NRIO_TWL_LIMIT in bootloader/source/ram-launch.h and the file installer.
LAUNCHER_LIMIT = 0x200000


def check_launcher(name, image):
    code, unit = {"xmenu.dat": (b"XUFM", 2), "xulumenu.dsi": (b"XUTW", 3)}[name]
    length = len(image)
    if not 0x4000 <= length <= LAUNCHER_LIMIT or length % 4:
        raise SystemExit(f"{name}: {length} bytes, expected a word-aligned launcher "
                         f"between 16384 and {LAUNCHER_LIMIT} bytes")
    if image[12:16] != code or image[18] != unit:
        raise SystemExit(f"{name}: got code {image[12:16]!r}, unit {image[18]}, "
                         f"expected {code!r}, unit {unit}")
    declared = unpack_from("<I", image, 0x210)[0]
    if declared != length:
        raise SystemExit(f"{name}: TWL header declares {declared} bytes, file has {length}")
    end = 0x4000
    for field, cpu in ((0x20, "ARM9"), (0x30, "ARM7"), (0x1c0, "ARM9i"), (0x1d0, "ARM7i")):
        offset, _, _, size = unpack_from("<4I", image, field)
        if offset < end or not size or (offset | size) & 3 or offset + size > length:
            raise SystemExit(f"{name}: invalid {cpu} section at {offset:#x}, size {size:#x}, "
                             f"previous end {end:#x}, file size {length:#x}")
        end = offset + size


def stock_stage2(root):
    # The vendored Nintendo LZ10 image stops before the optional banner.
    data = (root / "XuluMenu/arm9/binaries/stage2.srl").read_bytes()
    if sha256(data).hexdigest() != "090e8f3bfc59c8e0b8d70f8810c0a4f675f6797967664635c61a28cdf22bf512":
        raise SystemExit("Unrecognized stock stage2.srl")
    out = bytearray()
    size = int.from_bytes(data[1:4], "little")
    pos = 4
    while len(out) < size:
        flags = data[pos]
        pos += 1
        for bit in range(7, -1, -1):
            if flags & (1 << bit):
                token = int.from_bytes(data[pos:pos+2], "big")
                pos += 2
                distance = (token & 0xfff) + 1
                for _ in range((token >> 12) + 3):
                    out.append(out[-distance])
            else:
                out.append(data[pos])
                pos += 1
            if len(out) >= size:
                break
    if len(out) != 0x14600 or zlib.crc32(out) != 0x4d7f85f2:
        raise SystemExit("Invalid expanded safe-mode image")
    return out


def main():
    if len(sys.argv) != 2:
        raise SystemExit("Usage: embed_bundle.py /path/to/nrioTool-checkout")
    root = Path(sys.argv[1])
    starter = root / "assets/starter.zip"
    if sha256(starter.read_bytes()).hexdigest() != STARTER_SHA:
        raise SystemExit("Unexpected compressed starter assets.")
    with ZipFile(starter) as archive:
        runtime = archive.read("udisk-1.45.bin")
        if len(runtime) != 0xc0000 or sha256(runtime).hexdigest() != RUNTIME_SHA:
            raise SystemExit("Unexpected uDisk payload.")
        chunks = [runtime[i:i + 0x20000] for i in range(0, len(runtime), 0x20000)]
        chunks += [archive.read(name) for name in STARTER_FILES]
    # Keep the images in NitroFS so the DS recovery tools retain their heap.
    manifest = bytearray()
    for name in ("xulumenu.dsi", "xmenu.dat"):
        image = (root / "XuluMenu" / name).read_bytes()
        check_launcher(name, image)
        manifest += pack("<II", len(image), zlib.crc32(image))
    chunks.append(stock_stage2(root))
    chunks.append(manifest)  # The launcher manifest remains the final asset.
    index, compressed = bytearray(), bytearray()
    header = b"NRIOSD01" + pack("<I", len(chunks))
    for source in chunks:
        packed = zlib.compress(source, 9)
        index += pack("<4I", len(header) + len(chunks) * 16 + len(compressed),
                      len(packed), len(source), zlib.crc32(source))
        compressed += packed
    output = root / "data/nrio_bundle.bin"
    output.parent.mkdir(exist_ok=True)
    data = header + index + compressed
    if not output.exists() or output.read_bytes() != data:
        output.write_bytes(data)
    # Previous builds placed an uncompressed copy here.
    try:
        (root / "data/udisk_145.bin").unlink()
    except FileNotFoundError:
        pass
    print(f"Packed {len(chunks)} resident assets into {len(data):,} bytes.")


if __name__ == "__main__":
    main()
