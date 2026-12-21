"""Exercise linked nrioTool menu routing. Intercept display, hardware and tool entry."""
import struct
import subprocess
from pathlib import Path
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1,
                               UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP)

nm = subprocess.check_output(["arm-none-eabi-nm","arm9/nrioTool.elf"],text=True)
sym = {w[2]: int(w[0],16) for line in nm.splitlines() if len(w:=line.split())==3}
rom = Path("nrioTool.nds").read_bytes()
offset,_,base,size = struct.unpack_from("<4I",rom,32)
stop=0x023ff000
A,B,UP,DOWN,LEFT,RIGHT,TOUCH=1,2,64,128,32,16,4096
assert "debugMode" not in sym and "UpdateDebugText" not in sym

def replay(keys,dsi=True,foreign=False,emergency=False,sd=True,usb=False):
    c=Uc(UC_ARCH_ARM,UC_MODE_ARM)
    c.mem_map(0x02000000,0x1000000)
    c.mem_write(base,rom[offset:offset+size])
    c.mem_write(sym['__bss_start__'],bytes(sym['__bss_end__']-sym['__bss_start__']))
    for name,val in (("wasDSi",dsi),("SCFGUnlocked",dsi),("sdMounted",sd),("nitroFSMounted",sd),
                     ("WarningPosted",False),("ErrorState",False)):
        c.mem_write(sym[name],bytes([val]))
    root=stop+32 if sd else 0
    c.mem_write(stop+32,b'sd:/nrioFiles\0')
    c.reg_write(UC_ARM_REG_SP,stop-256)
    c.reg_write(UC_ARM_REG_LR,stop|1)
    c.reg_write(UC_ARM_REG_R0,root if emergency else 0)
    views=[]
    calls=[]
    def text_at(ptr):
        return bytes(c.mem_read(ptr,64)).split(b'\0')[0].decode()
    def hook(u,pc,size,name):
        result=stubs[name]
        if name=="DrawPicker":
            title=text_at(c.reg_read(UC_ARM_REG_R0))
            ptr=c.reg_read(UC_ARM_REG_R1)
            total=c.reg_read(UC_ARM_REG_R2)
            start=c.reg_read(UC_ARM_REG_R3)
            selected=struct.unpack("<I",c.mem_read(c.reg_read(UC_ARM_REG_SP),4))[0]
            count=min(7,total-start)
            labels=[text_at(p) for p in struct.unpack("<%dI"%count,c.mem_read(ptr,count*4))]
            assert start<=selected<start+count, (title,labels,selected)
            views.append((title,labels,selected))
        elif name=="keysDown":
            result=keys.pop(0)
        elif name=="touchRead":
            # Touch the second row of the full Utility Menu.
            c.mem_write(c.reg_read(UC_ARM_REG_R0),struct.pack('<6H',0,0,50,55,0,0))
        elif name=="nrioTool_sd_recovery":
            calls.append(c.reg_read(UC_ARM_REG_R0))
        c.reg_write(UC_ARM_REG_R0,int(result))
        c.reg_write(UC_ARM_REG_PC,c.reg_read(UC_ARM_REG_LR))
    stubs=dict(LoadTopScreen=0,WorkspaceEnd=0,DrawPicker=0,nrio_slot1_allowed=not foreign,
               nrio_cart_probe_is_foreign=foreign,nrio_slot1_changed=0,scanKeys=0,keysDown=0,
               swiWaitForVBlank=0,touchRead=0,nrioTool_sd_recovery=0,
               _ZL19RecoveryStorageRootv=root,_ZL17UsbMountAvailablev=usb,
               _ZL18ServiceSlot1Changev=0,_Z13nrioMenuClickv=0)
    for name in stubs:
        c.hook_add(UC_HOOK_CODE,hook,name,begin=sym[name],end=sym[name])
    c.emu_start(sym["_ZL14RunUtilityMenuPKc"]|1,stop,count=500000)
    assert not keys and c.reg_read(UC_ARM_REG_PC)==stop,(views,keys)
    return views,calls

home=['Check Cart','XuluMenu','XuluDisk Manager','Saves','Diagnostics','Recovery','More tools']
assert replay([B])[0][0][1]==home
for i,name in enumerate(home[1:],1):
    views,calls=replay([DOWN]*i+[A,B,B])
    assert not calls and views[-2][0]==name and views[-1][0]=="Utility Menu",views
assert replay([TOUCH,TOUCH,B,B])[0][-2][0]=="XuluMenu"
assert replay([DOWN,DOWN,A,A,B,B])[1]==[20]
assert replay([UP,A,B,B])[0][-2][0]=="More tools"
assert replay([B],dsi=False,sd=False,usb=True)[0][0][1]==['Check Cart','Mount USB drive','More tools']
assert replay([B],emergency=True)[0][0][1]==['Check Cart','XuluDisk Manager','Diagnostics','Recovery']
assert replay([B],foreign=True)[0][0][1]==['Check Cart','Diagnostics','Recovery','More tools']
assert replay([B],sd=False)[0][0][1]==['Check Cart','XuluMenu','Saves','Diagnostics','More tools']
pages=replay([DOWN]*5+[A,DOWN,DOWN,A,RIGHT,LEFT,B,B,B])[0]
assert any(t=='Advanced NAND tools' and pos==7 for t,_,pos in pages)
print('PASS ARM9 menu groups, touch, paging, read-only review, DS, DSi, no SD, recovery and foreign cart')
