"""Check the retail images in NitroFS and replay the bundled ARM7 DSi handoff."""
from pathlib import Path
from struct import pack, pack_into, unpack_from
import runpy
import subprocess
import zlib

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_MEM_READ
from unicorn.arm_const import UC_ARM_REG_SP, UC_ARM_REG_PC, UC_ARM_REG_LR, UC_ARM_REG_R0

root = Path(__file__).resolve().parents[1]
rom = (root / "nrioTool.nds").read_bytes()
fnt, _, fat, _ = unpack_from("<4I", rom, 0x40)
offset, first = unpack_from("<IH", rom, fnt)
pos = fnt + offset
files = {}
while rom[pos]:
    length = rom[pos]
    pos += 1
    if length & 128:
        pos += (length & 127) + 2
        continue
    start, end = unpack_from("<II", rom, fat + first * 8)
    files[rom[pos:pos + length].decode()] = rom[start:end]
    first += 1
    pos += length

index = (root / "data/nrio_bundle.bin").read_bytes()
assert index in rom
count = unpack_from("<I", index, 8)[0]
offset, size, length, crc = unpack_from("<4I", index, 12 + 16 * (count - 1))
manifest = zlib.decompress(index[offset:offset + size])
assert len(manifest) == length == 16 and zlib.crc32(manifest) == crc
for i, name in enumerate(("xulumenu.dsi", "xmenu.dat")):
    data = files[name]
    assert data == (root / "XuluMenu" / name).read_bytes()
    assert b"Stock uDisk recovery" not in data
    assert (len(data), zlib.crc32(data)) == unpack_from("<II", manifest, 8 * i)
    print(name, len(data), "bytes verified")
assert "xBootStrap.nds" not in files
assert not {"xulumenu.nds", "xulumenu.bin", "udisk-bridge.nds", "udisk-replacement.nds"} & set(files)
for text in (b"Flash XuluMenu to uDisk", b"Install xulumenu.bin", b"Install XuluMenu to NAND"):
    assert text not in rom
assert b"Install XuluMenu (file)" in rom
print("PASS file-only XuluMenu installation and no legacy firmware images")

loader = (root / "data/load.bin").read_bytes()
assert loader in rom
symbols = {fields[2]: int(fields[0], 16)
           for row in subprocess.check_output(["arm-none-eabi-nm", root / "bootloader/load.elf"],
                                              text=True).splitlines()
           if len(fields := row.split()) == 3}


def replay(image, valid, tag=0):
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    for base, size in [(0x02000000, 0x1000000), (0x037f8000, 0x18000),
                       (0x03fff000, 0x1000), (0x04000000, 0x10000), (0x06020000, 0x20000)]:
        cpu.mem_map(base, size)
    cpu.mem_write(0x06020000, loader)
    cpu.mem_write(symbols["tmpData"], pack("<I", 0x02ffc000))
    cpu.mem_write(0x02ffc000, pack("<IHHII", 0, 255, 1, tag, len(image)))
    cpu.mem_write(0x02600000, image)
    config = pack("<I", 0x93fffb00)
    cpu.mem_write(0x04004008, config)
    cpu.reg_write(UC_ARM_REG_SP, symbols["__sp_usr"])

    def sync(emu, access, address, size, value, ctx):
        state = emu.mem_read(address, 2)[1]
        emu.mem_write(address, bytes([3 if state == 1 else 1, state]))

    def bios(emu, address, size, ctx):
        emu.reg_write(UC_ARM_REG_R0, 0)
        emu.reg_write(UC_ARM_REG_PC, emu.reg_read(UC_ARM_REG_LR))

    cpu.hook_add(UC_HOOK_MEM_READ, sync, begin=0x04000180, end=0x04000180)
    for name in ("readFirmware", "swiCRC16"):
        cpu.hook_add(UC_HOOK_CODE, bios, begin=symbols[name], end=symbols[name])
    cpu.emu_start(symbols["arm7_main"], symbols["arm7_reset"],
                  count=8000000 if valid else 50000)
    if not valid:
        assert cpu.mem_read(0x04000181, 1) == bytes([8])
        return
    assert cpu.reg_read(UC_ARM_REG_PC) == symbols["arm7_reset"]
    assert cpu.mem_read(0x04004008, 4) == config
    assert cpu.mem_read(0x02ffe000, 4096) == image[:4096]
    assert cpu.mem_read(0x02fffe00, 0x170) == image[:0x170]
    for field in (0x20, 0x30, 0x1c0, 0x1d0):
        offset, _, dest, size = unpack_from("<4I", image, field)
        assert cpu.mem_read(dest, size) == image[offset:offset + size]


replay(files["xulumenu.dsi"], True)
replay(files["xmenu.dat"], False)
replay(files["xulumenu.dsi"][:-512], False)
cart_tag = int.from_bytes(b'XUFM', 'little')
replay(files['xmenu.dat'], True, cart_tag)
replay(files['xulumenu.dsi'], False, cart_tag)
replay(files['xmenu.dat'][:-512], False, cart_tag)
replay(files['xmenu.dat'], False, 1)
# Exercise the packer and the linked loader at the exact same boundary.
# Put actual ARM7i data above the former 1 MiB limit so a truncated copy fails.
bundle = runpy.run_path(str(root / 'embed_bundle.py'))
check_launcher = bundle['check_launcher']
limit = bundle['LAUNCHER_LIMIT']
assert limit == 0x200000


def reject(name, image):
    try:
        check_launcher(name, image)
    except SystemExit as error:
        assert name in str(error)
        return
    raise AssertionError(f"Accepted invalid launcher {name}")


for name, tag in (("xulumenu.dsi", 0), ("xmenu.dat", cart_tag)):
    original = files[name]
    check_launcher(name, original)
    offset, _, _, size = unpack_from("<4I", original, 0x1d0)
    expanded = bytearray(original.ljust(limit, b'\0'))
    expanded[-size:] = original[offset:offset+size]
    pack_into("<I", expanded, 0x1d0, limit-size)
    pack_into("<I", expanded, 0x210, limit)
    check_launcher(name, expanded)
    replay(bytes(expanded), True, tag)
    expanded.extend(bytes(4))
    pack_into("<I", expanded, 0x210, len(expanded))
    reject(name, expanded)
    replay(bytes(expanded), False, tag)
    reject(name, original[:-512])
    for field in (12, 18, 0x210, 0x30):
        damaged = bytearray(original)
        damaged[field] ^= 1
        reject(name, damaged)
print("PASS launcher size boundaries, header diagnostics and high ARM7i source offsets")

import sys
for fixture in sys.argv[1:]:
    replay(Path(fixture).read_bytes(), True, cart_tag)
print("PASS separate ARM7 RAM handoffs for bundled and cart menus, bad tags and truncation")

# Retired action numbers must return without reaching any hardware,
# including the dispatcher's default safe-mode installation path.
arm9 = {w[2]:int(w[0],16) for line in subprocess.check_output(
    ["arm-none-eabi-nm",root/"arm9/nrioTool.elf"],text=True).splitlines()
    if len(w:=line.split())==3}
assert not {"nrio_install_hidden_xulu","nrio_install_retail_xulu"} & arm9.keys()
assert {"nrio_install_region","nrio_install_custom_udisk"} <= arm9.keys()
offset, _, base, size = unpack_from("<4I",rom,0x20)
for action in (10,18):
    cpu=Uc(UC_ARCH_ARM,UC_MODE_ARM)
    cpu.mem_map(base,0x400000)
    cpu.mem_write(base,rom[offset:offset+size])
    stop=base+0x3f0000
    cpu.reg_write(UC_ARM_REG_SP,stop-512)
    cpu.reg_write(UC_ARM_REG_LR,stop|1)
    cpu.reg_write(UC_ARM_REG_R0,action)
    cpu.emu_start(arm9["nrioTool_sd_recovery"]|1,stop,count=64)
    assert cpu.reg_read(UC_ARM_REG_PC)==stop and cpu.reg_read(UC_ARM_REG_R0)==0
print("PASS retired firmware commands return immediately")
