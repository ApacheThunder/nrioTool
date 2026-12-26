"""Replay the experimental bank setup UI. All storage and raw operations are mocked."""
import struct
import subprocess
from pathlib import Path

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_LR, UC_ARM_REG_SP

symbols = {f[2]: int(f[0], 16) for line in subprocess.check_output(
    ['arm-none-eabi-nm', 'arm9/nrioTool.elf'], text=True).splitlines()
    if len(f := line.split()) == 3}
migration = 'bank_move_install' in symbols
setup = 'bank_install' in symbols
assert migration or setup
image = Path('nrioTool.nds').read_bytes()
offset, _, base, size = struct.unpack_from('<4I', image, 32)
stop = 0x023ff000
A, B, X = 1, 2, 1024
confirm = 512 | 256 | A


def replay(mode,moving):
    install = 'bank_move_install' if moving else 'bank_install'
    backup = 'bank_move_backup' if moving else 'bank_backup'
    verify = 'bank_move_verify' if moving else 'bank_verify_install'

    u = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    u.mem_map(base, 0x1000000)
    u.mem_write(base, image[offset:offset+size])
    start = symbols['__bss_start__']
    u.mem_write(start, bytes(symbols['__bss_end__']-start))
    u.mem_write(stop+16, b'Stopped by test\0')
    u.mem_write(symbols["sdMounted"],bytes([mode!="no SD"]))
    events, lines = [], []
    down = ([B] if mode in ('blocked','no SD','no spare') else [X | B if mode == 'back' else X, B])
    held = [confirm]*180
    if mode == 'cancel':
        held[-1] |= B
    elif mode == 'release':
        held[179:] = [0, confirm, B]

    held[:0] = [confirm, 0]  # a held chord cannot start the timer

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
            assert bool(armed) == (name == install), name
            if moving:
                target = int.from_bytes(cpu.mem_read(symbols['move_target'],4),'little')
                assert target == (0x480000 if name==install else 0)
                if name == 'bank_inspect':
                    job = cpu.reg_read(UC_ARM_REG_R1)
                    cpu.mem_write(job,struct.pack('<III',0x480000,0x440000,128))
                    if mode != 'blocked':
                        cpu.mem_write(job+81,b'issue\0')
                    result = stop+16
            if not moving and name=='bank_inspect' and mode!='blocked':
                job=cpu.reg_read(UC_ARM_REG_R1)
                cpu.mem_write(job,struct.pack('<6I',0x400000,0x440000,128,0x1000000,0xf00000,2))
            if name == 'bank_inspect' and mode == 'blocked':
                result = stop+16
            elif name == 'bank_move_plan' and mode == 'no spare':
                result = stop+16
            elif name == backup:
                assert not held
                result = int(mode != 'backup')
            elif name == 'nrioTool_mount_report_cart':
                result = int(mode != 'remount' or events.count(name) == 1)
            elif name == 'nrioTool_mount_setup_cart':
                result = int(mode != 'mount')
            elif name == install and mode == 'install':
                result = stop+16
            elif name == verify:
                result = int(mode != 'recheck')
        cpu.reg_write(UC_ARM_REG_R0, result)
        cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))

    for name in ('SelectBotConsole','consoleClear','puts','iprintf','nrioUiWait','nrioUiScan',
                 'keysDown','keysHeld','nrio_slot1_allowed','nrioTool_check_cart_filesystem',
                 'nrioTool_mount_report_cart','nrioTool_mount_setup_cart','nrioTool_unmount_setup_cart',
                 'bank_inspect','bank_job_free',backup,install,verify) + (('free','bank_move_plan') if migration else ()):
        u.hook_add(UC_HOOK_CODE, hook, name, begin=symbols[name], end=symbols[name])
    u.reg_write(UC_ARM_REG_SP, stop-128)
    u.reg_write(UC_ARM_REG_LR, stop|1)
    u.emu_start(symbols['nrio_bank_menu']|1, stop, count=500000)
    assert u.reg_read(UC_ARM_REG_PC) == stop and not down, (mode, events, hex(u.reg_read(UC_ARM_REG_PC)), down, lines[:6])
    expected = ['nrioTool_check_cart_filesystem','nrioTool_mount_report_cart','bank_inspect',
                'nrioTool_unmount_setup_cart']
    if mode not in ('blocked','no SD','no spare','back','cancel','release'):
        expected.append(backup)
        if mode != 'backup':
            expected.append('nrioTool_mount_setup_cart')
            if mode != 'mount':
                expected.extend([install,'nrioTool_unmount_setup_cart'])
                if mode != 'install':
                    expected.append('nrioTool_mount_report_cart')
                    if mode != 'remount':
                        expected.extend([verify,'nrioTool_unmount_setup_cart'])
    if moving and mode not in ('blocked','no SD'):
        expected.insert(3,'bank_move_plan')
    assert events == expected + ['bank_job_free'], (mode, events)
    success = b'New bank verified.' if moving else b'Banks installed and verified.'
    assert any(line.startswith(success) for line in lines) == (mode == 'ok'), (mode, lines)


for moving in (False, True):
    if not (migration if moving else setup): continue
    for case in ('blocked','back','cancel','release','backup','mount','install','remount','recheck','ok','no SD'):
        replay(case,moving)
    if moving: replay('no spare',True)
    print('PASS ARM9', 'migration' if moving else 'first-time setup', 'release, cancel, SD backup, writes, recheck')

if migration:
    u=Uc(UC_ARCH_ARM,UC_MODE_ARM)
    u.mem_map(base,0x1000000)
    u.mem_write(base,image[offset:offset+size])
    def put(name,value):
        u.mem_write(symbols[name],struct.pack('<I',value))
    def yes(cpu,pc,length,name):
        cpu.reg_write(UC_ARM_REG_R0,1)
        cpu.reg_write(UC_ARM_REG_PC,cpu.reg_read(UC_ARM_REG_LR))
    for name in ['nrio_slot1_allowed','nrioTool_mounted_cart_sectors']:
        u.hook_add(UC_HOOK_CODE,yes,name,begin=symbols[name],end=symbols[name])
    def allowed(address):
        u.reg_write(UC_ARM_REG_R0,address)
        u.reg_write(UC_ARM_REG_LR,stop|1)
        u.reg_write(UC_ARM_REG_SP,stop-128)
        u.emu_start(symbols['allowed']|1,stop,count=10000)
        assert u.reg_read(UC_ARM_REG_PC)==stop
        return bool(u.reg_read(UC_ARM_REG_R0))
    put('nrio_sector_capacity',0x200000)
    put('nrio_bus_fault',0)
    for pages in [64,128]:
        start=pages<<17
        table=start-0x100000
        put('nrio_pages_per_block',pages)
        put('nrio_nand_data_base',start)
        put('nrio_block_table_address',table)
        u.mem_write(stop+256,struct.pack('<6I',0x400000,0x480000,pages,start,table,0))
        put('armed',stop+256)
        put('move_target',0x480000)
        for at in range(0x400000,0x600000,2048):
            assert allowed(at)==(0x480000<=at<0x4c0000),hex(at)
        assert not allowed(0x480001)
        put('move_target',0)
        assert not allowed(0x400000) and not allowed(0x480000)
        if setup:
            u.mem_write(stop+256+20,struct.pack('<I',2))
            for at in range(0x400000,0x600000,2048):
                assert allowed(at)==(at<0x440000 or 0x480000<=at<0x4c0000)
            put('move_target',0x480000)
            assert not allowed(0x480000)
            u.mem_write(stop+256+20,bytes(4))
        put('move_target',0x480000)
        put('nrio_bus_fault',1)
        assert not allowed(0x480000)
        put('nrio_bus_fault',0)
        put('armed',0)
        assert not allowed(0x480000)
    print('PASS ARM9 writer guard across 2048 page addresses, lost bus and disarmed state')
