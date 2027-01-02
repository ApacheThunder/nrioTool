"""Run with a fresh XuluMenu build and optionally the reviewed release."""
from pathlib import Path
import sys
import runpy
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from prepare_nitrofs import check_disk

image = Path(sys.argv[1]).read_bytes()
assert image[0x170:0x17c] == b"XULUDISK\x01\0\0\0"
check_disk(image)
if len(sys.argv) > 2:
    historical = Path(sys.argv[2]).read_bytes()
    check_disk(historical)
    package = runpy.run_path(str(Path(__file__).resolve().parents[1] / "tools/package-xulu.py"))
    with tempfile.TemporaryDirectory() as tmp:
        menu = Path(tmp)
        for kind, correct, wrong in (("development", image, historical),
                                     ("historical", historical, image)):
            path = package["firmware_path"](menu, kind)
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(correct)
            package["verify_disk"](menu, kind, correct)
            for on_disk in (correct, wrong):
                path.write_bytes(on_disk)
                try:
                    package["verify_disk"](menu, kind, wrong)
                except ValueError:
                    continue
                raise AssertionError(f"Accepted wrong {kind} firmware")
for offset in (0x12, 0x80, 0x170, 0x178, 0x17c, 0x8000, len(image) - 1):
    changed = bytearray(image)
    changed[offset] ^= 1
    try:
        check_disk(changed)
    except ValueError:
        continue
    raise AssertionError(f"Accepted corrupt byte at {offset:#x}")
print("PASS firmware packaging, marker version and corruption checks")
