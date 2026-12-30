"""Exercise direct-boot conversion with just the shipped nrioTool binary."""
from hashlib import sha256
from pathlib import Path
from struct import pack, pack_into, unpack_from
import subprocess
import sys
from tempfile import TemporaryDirectory
import zlib

rom = Path(sys.argv[1]).read_bytes()
bundle = rom[rom.rindex(b"NRIOSD01"):]
assert unpack_from("<I", bundle, 8)[0] == 13


def asset(index):
    offset, length, size, crc = unpack_from("<4I", bundle, 12 + index * 16)
    data = zlib.decompress(bundle[offset:offset + length])
    assert len(data) == size and zlib.crc32(data) == crc
    return data


stage = asset(11)
assert zlib.crc32(stage) == 0x4d7f85f2
runner = Path(sys.argv[2]).resolve()
with TemporaryDirectory() as scratch:
    tmp = Path(scratch)
    (tmp / "stage2.bin").write_bytes(stage)
    (tmp / "stock.bin").write_bytes(b"".join(asset(i) for i in range(6)))
    (tmp / "blank.bin").write_bytes(b"".join(pack("<I", ((i % 8) * 0x4000 - 1) & 0xffffffff)
                                          for i in range(0x4000)))
    # Synthetic DS game header and one allocation starting at the secondary table.
    main = bytearray([255]) * 0x140000
    for i in range(8):
        pack_into("<I", main, 0x8000 + i * 4, 0x40000 + i * 0x4000)
    header = bytearray(512)
    pack_into("<8I", header, 0x20, 0x4000, 0x2000000, 0x2000000, 512,
              0x8000, 0x3800000, 0x3800000, 512)
    pack_into("<I", header, 0x80, 0x20000)
    crc = 0xffff
    for b in header[:0x15e]:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ (0xa001 if crc & 1 else 0)
    pack_into("<H", header, 0x15e, crc)
    main[0x40000:0x40200] = header
    # Force even the padded uDisk chunks to differ so every erase is exercised.
    for offset in range(0x80000, 0x140000, 0x20000):
        main[offset] = 0x5a
    (tmp / "main.bin").write_bytes(main)
    for variant in (0x19, 0x11):
        spare = bytearray([255]) * 4096
        for page in (1, 4, 5):
            pos = page * 64
            spare[pos:pos + 55] = stage[0x14200:0x14237]
            spare[pos + 55] = variant
        (tmp / "spare.bin").write_bytes(spare)
        folder = tmp / f"cart-{variant:02x}"
        folder.mkdir()
        subprocess.run([runner, "main.bin", "spare.bin", folder.name, "stock.bin", "blank.bin"],
                       cwd=tmp, check=True)
        assert "Bundled safe mode" in (folder / "CONVERSION-PREVIEW.TXT").read_text()
        assert "Source: universal safe mode" in (folder / "CONVERSION-PREVIEW.TXT").read_text()
        for pages in (64, 128):
            safe = (folder / f"boot-{pages}.bin").read_bytes()
            # Byte-identical to the independently assembled BootLab candidate.
            assert sha256(safe).hexdigest() == "fa0034797cab3da4100528b91f1923c3ec5883f0164e9e7bde26a3de8fdbcb58"
            assert unpack_from("<III", safe, 0x34) == (0x02380000, 0x02380000, 512)
        print(f"PASS universal safe mode {variant:02x}, conversion and rollback")
