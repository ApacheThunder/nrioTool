"""Verify the actual bundled XMenu slice and all three linked launch resources."""
from pathlib import Path
import ctypes as ct
import struct
import subprocess
import tempfile
from zipfile import ZipFile
import zlib

root = Path(__file__).resolve().parents[1]
with ZipFile(root / "assets/starter.zip") as archive:
    stock = archive.read("xmenu.dat")
parts = [(0x4559c, 0x314), (0x88e50, 0x1f4), (0x891d8, 0x1960)]
resources = b"".join(stock[offset:offset+size] for offset, size in parts)
for name in ("xmenu.dat", "xulumenu.dsi"):
    assert (root / "XuluMenu" / name).read_bytes().count(resources) == 1

rom = (root / "nrioTool.nds").read_bytes()
bundle = rom[rom.rindex(b"NRIOSD01"):]
start, packed, length, crc = struct.unpack_from("<4I", bundle, 12+6*16)
assert length == len(stock) and crc == zlib.crc32(stock)
with tempfile.TemporaryDirectory() as temp:
    work = Path(temp)
    (work / "bundle").write_bytes(bundle)
    (work / "asset.s").write_text('''.data
.global nrio_bundle_bin,nrio_bundle_bin_end
nrio_bundle_bin:
.incbin "bundle"
nrio_bundle_bin_end:
.section .note.GNU-stack,"",@progbits
''')
    subprocess.run(["cc", "-shared", "-fPIC", "-O2", "-Wall", "-Werror", "asset.s",
                    root / "arm9/source/common/assets/bundle-assets.c",
                    "-lz", "-o", "asset.so"], check=True, cwd=work)
    lib = ct.CDLL(str(work / "asset.so"))
    read = lib.nrio_asset_slice
    read.argtypes = (ct.c_uint, ct.c_size_t, ct.c_void_p, ct.c_size_t)
    read.restype = ct.c_bool
    out = ct.create_string_buffer(262144)
    assert read(6, 0x8ab3c, out, len(out))
    assert out.raw == stock[0x8ab3c:0x8ab3c+len(out)] and zlib.crc32(out.raw)==0x34f51407
    assert not read(6, len(stock)-len(out)+1, out, len(out))
    assert not read(6, -1, out, 1)
    assert not read(6, 0, None, 1)
    # Damage beyond the requested slice must fail the full-stream check.
    data = (ct.c_ubyte * len(bundle)).in_dll(lib, "nrio_bundle_bin")
    data[start+packed-1] ^= 1
    assert not read(6, 0x8ab3c, out, len(out))
print("PASS embedded 4 Mbit resources, setup pattern, bounds and corrupt stream")
