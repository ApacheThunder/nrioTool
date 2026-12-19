"""Replay the actual ARM9 settings entry, including C++ first-use initialization."""
from pathlib import Path
import struct
import subprocess
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3
from unicorn.arm_const import UC_ARM_REG_SP, UC_ARM_REG_PC, UC_ARM_REG_LR

symbols = subprocess.check_output(["arm-none-eabi-nm", "arm9/nrioTool.elf"], text=True)
sym = {f[2]: int(f[0], 16) for line in symbols.splitlines() if len(f := line.split()) == 3}
names = {v: k for k, v in sym.items()}
image = Path("nrioTool.nds").read_bytes()
offset, _, base, length = struct.unpack_from("<4I", image, 32)
cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
cpu.mem_map(0x02000000, 0x1000000)
cpu.mem_write(base, image[offset:offset+length])
start = sym["__bss_start__"]
cpu.mem_write(start, bytes(sym["__bss_end__"]-start))
STOP = 0x02ff0000
cpu.mem_write(STOP+4, struct.pack("<I", 2))  # ENOENT
stubs = dict(SelectBotConsole=0, consoleClear=0, puts=0, printf=0,
             nrioTool_check_cart_filesystem=0, nrioTool_mount_setup_cart=1,
             nrioTool_unmount_setup_cart=0, nrio_slot1_allowed=1,
             swiWaitForVBlank=0, keysDown=2, scanKeys=0, fopen=0, __errno=STOP+4)
events = []
rows = []
keys = []

def string(ptr):
    return bytes(cpu.mem_read(ptr, 64)).split(b"\0", 1)[0]

def hook(u, pc, size, data):
    name = names.get(pc)
    assert name not in ("abort", "_exit", "__cxa_throw"), (name, events)
    if name not in stubs:
        return
    events.append(name)
    result = stubs[name]
    if name == "fopen":
        assert string(u.reg_read(UC_ARM_REG_R1)) == b"rb"
    elif name == "printf":
        if string(u.reg_read(UC_ARM_REG_R2)) == b"Auto XMenu":
            rows.append(string(u.reg_read(UC_ARM_REG_R3)))
    elif name == "keysDown":
        result = keys.pop(0)
    u.reg_write(UC_ARM_REG_R0, result)
    u.reg_write(UC_ARM_REG_PC, u.reg_read(UC_ARM_REG_LR))

cpu.hook_add(UC_HOOK_CODE, hook)
for presses, expected in [([1, 2], [b"On", b"Off"]), ([2], [b"On"])]:
    events.clear()
    rows.clear()
    keys[:] = presses
    cpu.reg_write(UC_ARM_REG_SP, STOP-512)
    cpu.reg_write(UC_ARM_REG_LR, STOP | 1)
    cpu.emu_start(sym["_Z15RunXuluSettingsv"] | 1, STOP, count=50000)
    assert cpu.reg_read(UC_ARM_REG_PC) == STOP and not keys
    assert events.count("fopen") == 2 and events[-1] == "nrioTool_unmount_setup_cart"
    assert rows == expected, rows
print("PASS linked ARM9 settings entry, toggle, cancel, unmount and reopen")
