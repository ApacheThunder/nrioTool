"""Exercise the linked confirmation prompts without entering a write routine."""
from pathlib import Path
import struct
import subprocess
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R3, UC_ARM_REG_SP)

lines=subprocess.check_output(["arm-none-eabi-nm","arm9/nrioTool.elf"],text=True)
sym={r[2]:int(r[0],16) for line in lines.splitlines() if len(r:=line.split())==3}
image=Path("nrioTool.nds").read_bytes()
offset,_,base,length=struct.unpack_from("<4I",image,32)
stop=0x023ff000
cpu=Uc(UC_ARCH_ARM,UC_MODE_ARM)
cpu.mem_map(0x02000000,0x1000000)
cpu.mem_write(base,image[offset:offset+length])
cpu.mem_write(sym["__bss_start__"],bytes(sym["__bss_end__"]-sym["__bss_start__"]))
A,B,L,R=1,2,512,256

def intercept(c,pc,size,name):
    global pressed,held
    result=0
    calls.append(name)
    if name=="OperationPage":
        ptr=c.reg_read(UC_ARM_REG_R3)
        if ptr:
            prompts.append((c.reg_read(UC_ARM_REG_R0),bytes(c.mem_read(ptr,32)).split(b"\0")[0]))
    elif name=="nrio_slot1_changed": result=int(removed)
    elif name=="scanKeys": pressed,held=buttons.pop(0)
    elif name=="keysDown": result=pressed
    elif name=="keysHeld": result=held
    c.reg_write(UC_ARM_REG_R0,result)
    c.reg_write(UC_ARM_REG_PC,c.reg_read(UC_ARM_REG_LR))

for name in ("OperationPage","TopDebugOverlayBegin","TopDebugOverlayEnd","SelectTopConsole",
             "swiWaitForVBlank","nrio_slot1_changed","scanKeys","keysDown","keysHeld"):
    cpu.hook_add(UC_HOOK_CODE,intercept,name,begin=sym[name],end=sym[name])

def check(entry,disk,keys,ok,changed=False):
    global calls,prompts,buttons,removed
    calls,prompts,buttons,removed=[],[],list(keys),changed
    cpu.mem_write(sym["disk_panel_active"],bytes([disk]))
    cpu.reg_write(UC_ARM_REG_SP,stop-512)
    cpu.reg_write(UC_ARM_REG_LR,stop|1)
    cpu.emu_start(sym[entry]|1,stop,count=50000)
    assert cpu.reg_read(UC_ARM_REG_PC)==stop and not buttons
    assert cpu.reg_read(UC_ARM_REG_R0)==ok
    assert prompts[0]==(int(not disk),b"A   Allow" if entry=="nrio_confirm_padding_erase" else b"L + R + A   Write")
    assert calls.count("TopDebugOverlayBegin")==calls.count("TopDebugOverlayEnd")==int(not disk)

for disk in (False,True):
    for held_mask in (0,L,R):
        check("nrio_confirm_write",disk,[(A,A|held_mask),(B,B)],False)
    check("nrio_confirm_write",disk,[(A|B,A|B|L|R)],False)
    check("nrio_confirm_write",disk,[(0,A|L|R),(B,B)],False)
    check("nrio_confirm_write",disk,[(A,A|L|R)],True)
    check("nrio_confirm_write",disk,[],False,True)
check("nrio_confirm_padding_erase",False,[(A|B,A|B)],False)
check("nrio_confirm_padding_erase",False,[(A,A)],True)
check("nrio_confirm_padding_erase",False,[],False,True)
print("PASS 17 ARM9 confirmation cases including cancel priority, cart removal and shoulder guards")
