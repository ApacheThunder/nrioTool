"""Check a built nrioTool distribution for temporary hardware experiments."""
from pathlib import Path
import subprocess
import struct

rom = Path("nrioTool.nds").read_bytes()
symbols = subprocess.check_output(["arm-none-eabi-nm", "arm9/nrioTool.elf"])
for marker in (b"DS-Linker map probe", b"DS-Linker chunk scan", b"Browse legacy NRIO",
               b"sd:/LINK%03u", b"sd:/INDEX%03u", b"EDGES.PRT", b"TAGS.PRT"):
    assert marker not in rom, marker
for symbol in (b"nrio_linker_probe", b"nrio_linker_index", b"nrio_legacy_browser"):
    assert symbol not in symbols, symbol
assert b"nrio_file_browser" in symbols and b"nrio_legacy_mount" in symbols
print("PASS release menu excludes lab tools and keeps legacy File Browser support")

# Restrict lookup to the app's ARM9. NitroFS also contains patched launchers
# and can mask a stale root driver if the test searches the whole package.
driver = Path("nrio.dldi").read_bytes()
assert driver == Path("XuluMenu/nrio.dldi").read_bytes(), "Root and menu DLDI differ"
assert driver[0x60:0x64] == b"NRIO" and driver[13] == 14
assert driver[16:64].split(b"\0", 1)[0] == b"NAND FLASH CARD NRIO V2"
offset, _, _, size = struct.unpack_from("<4I", rom, 32)
arm9 = rom[offset:offset+size]
slot = arm9.index(b"\xed\xa5\x8d\xbf Chishm\0")
patched = arm9[slot:slot+len(driver)]
assert patched[15] >= driver[13] and slot + (1 << driver[13]) <= len(arm9)
# The patcher changes the reserved size and relocates the address fields.
assert patched[:15] == driver[:15] and patched[16:64] == driver[16:64]
assert patched[0x60:0x68] == driver[0x60:0x68] and patched[0x80:] == driver[0x80:]
print("PASS nrioTool ARM9 uses the matching NRIO V2 driver")
