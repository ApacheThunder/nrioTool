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
    for name in ("xulumenu.dsi", "xulumenu.nds"):
        image = (root / "XuluMenu" / name).read_bytes()
        twl = name.endswith(".dsi")
        if not 0x4000 <= len(image) <= 0x100000:
            raise SystemExit(f"Invalid {name} size")
        if twl:
            if (image[12:16] != b"XUTW" or image[18] != 3
                    or unpack_from("<I", image, 0x210)[0] != len(image)):
                raise SystemExit("Expected the standalone DSi launcher")
        elif len(image) > 0xc0000 or unpack_from("<2I", image, 0x80) != (len(image), 0x200):
            raise SystemExit("Expected a compact uDisk image up to 768 KiB")
        for field in ((0x20, 0x30, 0x1c0, 0x1d0) if twl else (0x20, 0x30)):
            offset, _, _, size = unpack_from("<4I", image, field)
            if offset < (0x4000 if twl else 0x200) or not size or offset + size > len(image):
                raise SystemExit(f"Invalid {name} executable section")
        manifest += pack("<II", len(image), zlib.crc32(image))
    chunks.append(manifest)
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
