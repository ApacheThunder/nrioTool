"""Use built NitroFS data to exercise local builds and tamper rejection."""
from pathlib import Path
import runpy
root = Path(__file__).resolve().parents[1]
kit = runpy.run_path(str(root/'tools/package-xulu.py'))
files = kit['nitro_files']((root/'nrioTool.nds').read_bytes())
image = files['XuluDisk-063.nds']
check = kit['check_disk']
check(image)
for idx in (0x170, 0x17c, len(image)-1):
    broken = bytearray(image)
    broken[idx] ^= 1
    try:
        check(broken)
    except ValueError:
        continue
    raise AssertionError('modified firmware accepted')
print('PASS embedded XuluDisk stamp, checksum and payload damage detection')
