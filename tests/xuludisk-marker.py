"""Run with a fresh XuluMenu build and optionally the reviewed release."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from prepare_nitrofs import check_disk

image = Path(sys.argv[1]).read_bytes()
assert image[0x170:0x17c] == b"XULUDISK\x01\0\0\0"
check_disk(image)
if len(sys.argv) > 2:
    check_disk(Path(sys.argv[2]).read_bytes())
for offset in (0x12, 0x80, 0x170, 0x178, 0x17c, 0x8000, len(image) - 1):
    changed = bytearray(image)
    changed[offset] ^= 1
    try:
        check_disk(changed)
    except ValueError:
        continue
    raise AssertionError(f"Accepted corrupt byte at {offset:#x}")
print("PASS firmware packaging, marker version and corruption checks")
