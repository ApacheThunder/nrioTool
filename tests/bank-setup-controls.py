"""Replay the experimental bank setup UI. All storage and raw operations are mocked."""
import struct
import subprocess
from pathlib import Path

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_LR, UC_ARM_REG_SP

symbols = {f[2]: int(f[0], 16) for line in subprocess.check_output(
    ['arm-none-eabi-nm', 'arm9/nrioTool.elf'], text=True).splitlines()
    if len(f := line.split()) == 3}
assert 'bank_install' in symbols, 'Build with BANK_WRITE=1 in a disposable build directory'
image = Path('nrioTool.nds').read_bytes()
offset, _, base, size = struct.unpack_from('<4I', image, 32)
stop = 0x023ff000
A, B, X = 1, 2, 1024
confirm = 512 | 256 | A


def replay(mode):
    u = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    u.mem_map(base, 0x1000000)
    u.mem_write(base, image[offset:offset+size])
    start = symbols['__bss_start__']
    u.mem_write(start, bytes(symbols['__bss_end__']-start))
    u.mem_write(stop+16, b'Stopped by test\0')
    events, lines = [], []
    down = ([B] if mode == 'blocked' else [X | B if mode == 'back' else X, B])
    held = [confirm]*180
    if mode == 'cancel':
        held[-1] |= B
    elif mode == 'release':
        held[179:] = [0, confirm, B]

    def hook(cpu, pc, length, name):
        arg = cpu.reg_read(UC_ARM_REG_R0)
        result = 0
        if name == 'puts':
            lines.append(bytes(cpu.mem_read(arg, 96)).split(b'\0')[0])
        elif name == 'keysDown':
            result = down.pop(0)
        elif name == 'keysHeld':
            result = held.pop(0)
        elif name == 'nrio_slot1_allowed':
            result = 1
        elif name.startswith(('bank_', 'nrioTool_')):
            events.append(name)
            armed = int.from_bytes(cpu.mem_read(symbols['armed'], 4), 'little')
            assert bool(armed) == (name == 'bank_install'), name
            if name == 'bank_inspect' and mode == 'blocked':
                result = stop+16
            elif name == 'bank_backup':
                assert not held
                result = int(mode != 'backup')
            elif name == 'nrioTool_mount_report_cart':
                result = int(mode != 'remount' or events.count(name) == 1)
            elif name == 'nrioTool_mount_setup_cart':
                result = int(mode != 'mount')
            elif name == 'bank_install' and mode == 'install':
                result = stop+16
            elif name == 'bank_verify_install':
                result = int(mode != 'recheck')
        cpu.reg_write(UC_ARM_REG_R0, result)
        cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))

    for name in ('SelectBotConsole','consoleClear','puts','iprintf','nrioUiWait','nrioUiScan',
                 'keysDown','keysHeld','nrio_slot1_allowed','nrioTool_check_cart_filesystem',
                 'nrioTool_mount_report_cart','nrioTool_mount_setup_cart','nrioTool_unmount_setup_cart',
                 'bank_inspect','bank_job_free','bank_backup','bank_install','bank_verify_install'):
        u.hook_add(UC_HOOK_CODE, hook, name, begin=symbols[name], end=symbols[name])
    u.reg_write(UC_ARM_REG_SP, stop-128)
    u.reg_write(UC_ARM_REG_LR, stop|1)
    u.emu_start(symbols['nrio_bank_menu']|1, stop, count=500000)
    assert u.reg_read(UC_ARM_REG_PC) == stop and not down
    expected = ['nrioTool_check_cart_filesystem','nrioTool_mount_report_cart','bank_inspect',
                'nrioTool_unmount_setup_cart']
    if mode not in ('blocked','back','cancel','release'):
        expected.append('bank_backup')
        if mode != 'backup':
            expected.append('nrioTool_mount_setup_cart')
            if mode != 'mount':
                expected.extend(['bank_install','nrioTool_unmount_setup_cart'])
                if mode != 'install':
                    expected.append('nrioTool_mount_report_cart')
                    if mode != 'remount':
                        expected.extend(['bank_verify_install','nrioTool_unmount_setup_cart'])
    assert events == expected + ['bank_job_free'], (mode, events)
    assert (b'Banks installed and verified.' in lines) == (mode == 'ok'), (mode, lines)


for case in ('blocked','back','cancel','release','backup','mount','install','remount','recheck','ok'):
    replay(case)
print('PASS 10 linked ARM9 bank setup cases including cancellation, writer scope and read-only recheck')
