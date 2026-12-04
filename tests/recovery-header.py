#!/usr/bin/env python3
"""Run the linked recovery-header retry against mocked Slot-1 transfers."""
from pathlib import Path
from struct import pack, unpack_from
from subprocess import check_output
import os
import sys

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_CODE
from unicorn.arm_const import (
    UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1,
    UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP, UC_CPU_ARM_946,
)

elf = Path(sys.argv[1] if len(sys.argv) > 1 else "arm9/nrioTool.elf")
nm = Path(os.environ["DEVKITARM"]) / "bin/arm-none-eabi-nm"
symbols = {name: int(address, 16)
           for line in check_output([nm, elf], text=True).splitlines()
           if len(fields := line.split()) == 3
           for address, _, name in (fields,)}
image = elf.read_bytes()
phoff, entry_size, entries = (unpack_from("<I", image, 28)[0],
                               *unpack_from("<HH", image, 42))


def crc16(seed, data):
    for byte in data:
        seed ^= byte
        for _ in range(8):
            seed = (seed >> 1) ^ (0xA001 if seed & 1 else 0)
    return seed


def base_header(code=b"DSGB", setup=0x10430000):
    header = bytearray(0x200)
    header[8:16] = pack("<I", setup) + code
    header[0x12] = 2  # Even this flag must not trigger an extended-header read.
    header[0x60:0x68] = b"\xff" * 8  # Never use the damaged ROMCTRL timings.
    header[0x15e:0x160] = pack("<H", crc16(0xffff, header[:0x15e]))
    return bytes(header)


def run(headers, setup, *, dsi=True, fail_transfer=False, eject=False,
        expected=True, foreign=False, setup_succeeds=True, timing=False, normal=False, normal_timeout=False):
    u = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
    u.ctl_set_cpu_model(UC_CPU_ARM_946)
    for base, size in ((0x01000000, 0x8000), (0x02000000, 0x400000),
                       (0x02ff0000, 0x10000), (0x04000000, 0x1000)):
        u.mem_map(base, size)
    for i in range(entries):
        kind, offset, vaddr, _, size = unpack_from("<IIIII", image, phoff + i * entry_size)
        if kind == 1 and size:
            u.mem_write(vaddr, image[offset:offset + size])
    u.mem_write(symbols["__dsimode"], bytes([dsi]))
    stop, foreign_out = 0x023fe000, 0x023fe008
    u.reg_write(UC_ARM_REG_R0, 0x023fc000 if normal else foreign_out)
    if normal: u.reg_write(UC_ARM_REG_R1, 0)
    u.reg_write(UC_ARM_REG_SP, 0x023ff000)
    u.reg_write(UC_ARM_REG_LR, stop | 1)
    events, commands, secure_flags = [], [], []

    def ret(value=0):
        u.reg_write(UC_ARM_REG_R0, value)
        u.reg_write(UC_ARM_REG_PC, u.reg_read(UC_ARM_REG_LR))

    def hook(_, addr, _size, _opaque):
        if addr == symbols["nrio_slot1_allowed"]:
            ret(not (eject and "disableSlot1" in events))
        elif addr in (symbols["disableSlot1"], symbols["enableSlot1"]):
            events.append("disableSlot1" if addr == symbols["disableSlot1"] else "enableSlot1")
            ret()
        elif addr == symbols["swiWaitForVBlank"]:
            ret()
        elif addr == symbols["swiCRC16"]:
            ret(crc16(u.reg_read(UC_ARM_REG_R0),
                      u.mem_read(u.reg_read(UC_ARM_REG_R1), u.reg_read(UC_ARM_REG_R2))))
        elif addr == symbols["cardDelay"]:
            assert u.reg_read(UC_ARM_REG_R0) == (0x0123 if normal else 0x051e)
            ret()
        elif addr == symbols["dumpTransfer"]:
            cmd = u.mem_read(u.reg_read(UC_ARM_REG_R3), 8)[7]
            commands.append(cmd)
            if (timing or normal) and cmd == 0x90 and not secure_flags:
                u.mem_write(u.reg_read(UC_ARM_REG_R1), pack("<I", 0x80000fc2))
            elif normal_timeout and cmd == 0x3c:
                # Leave the real transfer routine running against simulated
                # ROMCTRL. Nothing clears BUSY after the command starts.
                u.hook_del(trace_hook)
                return
            elif (timing or normal) and (secure_flags or cmd == 0x3c):
                secure_flags.append(u.reg_read(UC_ARM_REG_R0))
            else:
                assert cmd in (0x9f, 0), f"unexpected ROM command {cmd:02X}"
            if cmd == 0 and not secure_flags:
                assert u.reg_read(UC_ARM_REG_R2) == 128
                if fail_transfer:
                    ret(False)
                    return
                u.mem_write(u.reg_read(UC_ARM_REG_R1),
                            headers[commands.count(0) - 1])
            ret(True)
        elif addr == symbols["InitCartNandReadMode"]:
            events.append(u.reg_read(UC_ARM_REG_R0))
            ret(setup_succeeds)

    trace_hook = u.hook_add(UC_HOOK_CODE, hook)
    if normal:
        u.emu_start(symbols["cardInit"] | 1, stop, count=30000000)
        assert u.reg_read(UC_ARM_REG_PC) == stop
        if normal_timeout:
            assert u.reg_read(UC_ARM_REG_R0) == 0x17
            assert u.mem_read(0x040001a4, 4) == pack("<I", 0x20000000)
            assert commands == [0x9f, 0x9f, 0, 0x90, 0x3c], commands
        else:
            assert u.reg_read(UC_ARM_REG_R0) == 0
            assert commands[:4] == [0x9f, 0x9f, 0, 0x90]
            assert len(secure_flags) == 43
            assert secure_flags[:3] == [0x80000000, 0xa00001ad, 0xa00001ad]
            assert secure_flags[-1] == 0xa00061ad
        return
    entry = "nrio_prepare_nand_timing_retry" if timing else "nrio_prepare_nand_retry"
    u.emu_start(symbols[entry] | 1, stop, count=2000000)
    assert u.reg_read(UC_ARM_REG_PC) == stop
    assert bool(u.reg_read(UC_ARM_REG_R0)) == expected
    assert u.mem_read(foreign_out, 1) == bytes([foreign])
    assert events == (["disableSlot1"] if eject else
                      (["disableSlot1", "enableSlot1"] if dsi else []) +
                      ([] if setup is None else [setup]))
    if eject:
        assert not commands
    elif timing and expected:
        assert commands[:4] == [0x9f, 0x9f, 0, 0x90]
        assert len(secure_flags) == 43, secure_flags
        assert secure_flags[0] == 0x88000000
        assert secure_flags[1:3] == [0xa8001ea0] * 2
        assert secure_flags[-1] == 0xa8007ea0
    else:
        assert commands == [0x9f] * (2 if dsi else 1) + [0] * (1 if fail_transfer else len(headers))


run([base_header()], 0x10430000)
run([base_header(setup=0x10830000)], 0x10830000, dsi=False)
run([base_header(b"ABCD")], None, expected=False, foreign=True)
run([b"\xff" * 512] * 3, 0)
run([b"\xff" * 512, base_header()], 0x10430000)
run([], 0, fail_transfer=True, setup_succeeds=False)
run([], None, eject=True, expected=False)
run([base_header()], 0x10430000, timing=True)
run([base_header(b"ABCD")], None, expected=False, foreign=True, timing=True)
run([b"\xff" * 512] * 3, None, expected=False, timing=True)
normal_header = bytearray(base_header())
normal_header[0x12] = 0
normal_header[0x15e:0x160] = pack("<H", crc16(0xffff, normal_header[:0x15e]))
run([bytes(normal_header)], None, normal=True, normal_timeout=True)
normal_header[0x20:0x24] = pack("<I", 0x4000)
normal_header[0x60:0x68] = pack("<II", 0, 0x000801a5)
normal_header[0x6e:0x70] = pack("<H", 0x0123)
normal_header[0x15e:0x160] = pack("<H", crc16(0xffff, normal_header[:0x15e]))
run([bytes(normal_header)], None, normal=True)
print("Recovery header, bounded stock-timing retries and normal-init timeout passed.")
