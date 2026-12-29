"""Check a built nrioTool distribution for temporary hardware experiments."""
from pathlib import Path
import subprocess

rom = Path("nrioTool.nds").read_bytes()
symbols = subprocess.check_output(["arm-none-eabi-nm", "arm9/nrioTool.elf"])
for marker in (b"DS-Linker map probe", b"DS-Linker chunk scan", b"Browse legacy NRIO",
               b"sd:/LINK%03u", b"sd:/INDEX%03u", b"EDGES.PRT", b"TAGS.PRT"):
    assert marker not in rom, marker
for symbol in (b"nrio_linker_probe", b"nrio_linker_index", b"nrio_legacy_browser"):
    assert symbol not in symbols, symbol
assert b"nrio_file_browser" in symbols and b"nrio_legacy_mount" in symbols
print("PASS release menu excludes lab tools and keeps legacy File Browser support")
