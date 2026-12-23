"""Run the linked nrioTool USB selector and RAM staging path up to the loader."""
from pathlib import Path
import struct
import subprocess
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import (UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC,
                               UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)

symbols=subprocess.check_output(['arm-none-eabi-nm','arm9/nrioTool.elf'],text=True)
sym={w[2]:int(w[0],16) for row in symbols.splitlines() if len(w:=row.split())==3}
rom=Path('nrioTool.nds').read_bytes()
usb=Path('data/usb_mount.bin').read_bytes()
start,_,base,length=struct.unpack_from('<4I',rom,32)
assert len(usb)==sym['usb_mount_bin_end']-sym['usb_mount_bin'] <= 0x40000
assert b'Integrated NRIO Driver' in usb
assert rom[start:start+length].count(b'\xed\xa5\x8d\xbf Chishm\0')==1
ram,stop=0x02280000,0x023eff00

def replay(case):
    cpu=Uc(UC_ARCH_ARM,UC_MODE_ARM)
    cpu.mem_map(0x02000000,0x1000000)
    cpu.mem_write(base,rom[start:start+length])
    cpu.mem_write(sym['wasDSi'],bytes([case=='dsi']))
    cpu.mem_write(sym['__dsimode'],bytes([case=='dsi']))
    assert cpu.mem_read(sym['usb_mount_bin'],len(usb))==usb
    if case=='bad':
        cpu.mem_write(sym['usb_mount_bin']+0x28,struct.pack('<I',ram))
    events=[]
    def hook(c,pc,size,name):
        events.append(name)
        r=[c.reg_read(x) for x in (UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3)]
        if name=='launchEngine':
            assert r==[0xffffffff,0,0,len(usb)]
            c.emu_stop()
            return
        if name=='_Z7DoErrorPKcb':
            c.emu_stop()
            return
        if name=='DC_FlushRange':
            assert r[:2]==[ram,len(usb)] and c.mem_read(ram,len(usb))==usb
        c.reg_write(UC_ARM_REG_R0,int(case!='absent'))
        c.reg_write(UC_ARM_REG_PC,c.reg_read(UC_ARM_REG_LR))
    for name in ['nrio_slot2_usb_present','DC_FlushRange','launchEngine','_Z7DoErrorPKcb']:
        addr=sym[name]
        cpu.hook_add(UC_HOOK_CODE,hook,name,begin=addr,end=addr)
    cpu.reg_write(UC_ARM_REG_SP,stop-256)
    cpu.reg_write(UC_ARM_REG_LR,stop|1)
    cpu.emu_start(sym['_ZL10DoUsbMountv']|1,stop,count=1000000)
    if case=='ok':
        assert events==['nrio_slot2_usb_present','DC_FlushRange','launchEngine'],events
    else:
        assert events==([] if case=='dsi' else ['nrio_slot2_usb_present'])+['_Z7DoErrorPKcb'],events
        assert not any(cpu.mem_read(ram,len(usb)))
for case in ('ok','absent','dsi','bad'):
    replay(case)
print('PASS integrated USB staging, missing adapter, DSi exclusion and invalid ARM9 target')
