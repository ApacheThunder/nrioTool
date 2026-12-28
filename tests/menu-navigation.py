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

def replay(keys,dsi=True,foreign=False,emergency=False,sd=True,usb=False,save=0,raw=True,mounted=True,idle=True,map_ok=True,cart_file=False,fs=0,entry="utility",bundle=True):
    c=Uc(UC_ARCH_ARM,UC_MODE_ARM)
    c.mem_map(0x02000000,0x1000000)
    c.mem_write(base,rom[offset:offset+size])
    c.mem_write(sym['__bss_start__'],bytes(sym['__bss_end__']-sym['__bss_start__']))
    for name,val in (("wasDSi",dsi),("SCFGUnlocked",dsi),("sdMounted",sd),("nitroFSMounted",sd and bundle),
                     ("WarningPosted",False),("ErrorState",False)):
        c.mem_write(sym[name],bytes([val]))
    c.mem_map(0x01000000,0x8000)
    c.mem_write(sym['_ZL16rawNandAvailable'],bytes([raw]))
    c.mem_write(stop+128,b'Map unavailable\0')
    held=[A,A,0]
    root=stop+32 if sd else 0
    c.mem_write(stop+32,b'sd:/nrioFiles\0')
    c.reg_write(UC_ARM_REG_SP,stop-256)
    c.reg_write(UC_ARM_REG_LR,stop|1)
    c.reg_write(UC_ARM_REG_R0,root if emergency or entry=="disk" else 0)
    c.reg_write(UC_ARM_REG_R1,0)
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
        elif name=="OperationPage":
            title=text_at(c.reg_read(UC_ARM_REG_R1))
            body=bytes(c.mem_read(c.reg_read(UC_ARM_REG_R2),256)).split(b'\0')[0].decode()
            views.append((title,body,text_at(c.reg_read(UC_ARM_REG_R3))))
        elif name=="keysHeld":
            result=held.pop(0) if held else 0
        elif name=="nrioTool_prepare_xmenu_via_udisk":
            assert not held
            if cart_file:
                c.mem_write(c.reg_read(UC_ARM_REG_R1),struct.pack("<I",967680))
            calls.append("file" if cart_file else "map")
            c.mem_write(c.reg_read(UC_ARM_REG_R0),struct.pack("<I",456))
        elif name=="launchCartXuluMenu":
            assert c.reg_read(UC_ARM_REG_R0)==967680
            calls.append("ram")
            c.reg_write(UC_ARM_REG_PC,stop)
            return
        elif name=="runLaunchEngine":
            assert c.reg_read(UC_ARM_REG_R1)==456
            calls.append("launch")
            c.reg_write(UC_ARM_REG_PC,stop)
            return
        elif name=="keysDown":
            result=keys.pop(0)
        elif name=="touchRead":
            # Touch the second row of the full Utility Menu.
            c.mem_write(c.reg_read(UC_ARM_REG_R0),struct.pack('<6H',0,0,50,55,0,0))
        elif name=="_Z15InstallXuluMenuv":
            assert not held
            calls.append("install")
        elif name=="nrioTool_sd_recovery":
            calls.append(c.reg_read(UC_ARM_REG_R0))
        c.reg_write(UC_ARM_REG_R0,int(result))
        c.reg_write(UC_ARM_REG_PC,c.reg_read(UC_ARM_REG_LR))
    stubs=dict(LoadTopScreen=0,WorkspaceEnd=0,DrawPicker=0,nrio_slot1_allowed=not foreign,
               nrio_cart_probe_is_foreign=foreign,nrio_slot1_changed=0,scanKeys=0,keysDown=0,
               swiWaitForVBlank=0,touchRead=0,nrioTool_sd_recovery=0,
               _ZL19RecoveryStorageRootv=root,_ZL17UsbMountAvailablev=usb,
               _ZL18ServiceSlot1Changev=0,_Z13nrioMenuClickv=0)
    stubs.update(_Z15InstallXuluMenuv=0,OperationPage=0, TopDebugOverlayBegin=0, TopDebugOverlayEnd=0,
                 keysHeld=0, nrioTool_check_cart_filesystem=fs, nrioTool_mount_report_cart=mounted,
                 nrioTool_unmount_setup_cart=0, _ZN8filemenu12journalStateERA256_c=save,
                 _ZN8filemenu8saveIdleEv=idle, _ZL20InitSlotForXMenuBootv=0,
                 nrioTool_prepare_xmenu_via_udisk=0 if map_ok else stop+128,
                 _Z7SetSCFGv=0, runLaunchEngine=0,launchCartXuluMenu=0)
    for name in stubs:
        c.hook_add(UC_HOOK_CODE,hook,name,begin=sym[name],end=sym[name])
    start={"utility":"_ZL14RunUtilityMenuPKc","main":"_ZL8MainMenuv",
           "menu":"_ZL15MainInstallMenuv","disk":"_ZL14RunDiskInstallPKcb"}[entry]
    c.emu_start(sym[start]|1,stop,count=500000)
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
raw_label = "Back up SRAM (read only)"
assert raw_label in replay([UP,A,B,B],emergency=True)[0][-2][1]
assert raw_label in replay([DOWN]*5+[A,B,B])[0][-2][1]
assert raw_label not in replay([DOWN,DOWN,A,B,B],foreign=True)[0][-2][1]
pages=replay([DOWN]*5+[A,DOWN,DOWN,A,RIGHT,LEFT,B,B,B])[0]
assert any(t=='Advanced NAND tools' and pos==7 for t,_,pos in pages)
print('PASS ARM9 menu groups, touch, paging, read-only review, DS, DSi, no SD, recovery and foreign cart')


for stock in (False,True):
    select=[DOWN,DOWN,A,DOWN,DOWN]+([DOWN] if stock else [])+[A]
    assert replay(select+[B,B])[1]==[8 if stock else 21]
    if not stock:
        assert replay(select+[B,B],fs=2)[1]==[22]
    else:
        assert not replay(select+[A,B,B],fs=2)[1]
    for pending in (1,2):
        for choice in (B,A|B):
            views,calls=replay(select+[choice,B,B],save=pending)
            assert not calls
            assert any(title=='Boot XMenu/XuluMenu' and 'Reopen nrioTool' in body and
                       ('Return to stock' if stock else 'Install XuluDisk') in body
                       for title,body,_ in views)
        assert replay(select+[A],save=pending)[1]==['map','launch']
        assert replay(select+[A],save=pending,cart_file=True)[1]==['file','ram']
        views,calls=replay(select+[A,B,B,B],save=pending,map_ok=False)
        assert calls==['map'] and any(title=='Cart menu unavailable' for title,_,_ in views)
        views,calls=replay(select+[B,B,B],save=pending,raw=False)
        assert not calls and any(title=='Boot the N-Card normally' for title,_,_ in views)
    for blocked in (dict(fs=1),dict(save=3),dict(save=4),dict(save=5),dict(mounted=False),dict(idle=False)):
        views,calls=replay(select+[A,B,B],**blocked)
        assert not calls and any(title=='Save check stopped' for title,_,_ in views)
print('PASS pending and banked save prompts, held A, back, cart launch, map failure, unavailable boot and blocked writes')

setup=['Check Cart','Install XuluMenu','Install XuluDisk']
assert replay([B],entry="main")[0][0][1]==setup+['Utility Menu','Dump Cart Data','File Browser','Boot XMenu/XuluMenu']
for absent in (dict(foreign=True),dict(sd=False)):
    labels=replay([B],entry="main",**absent)[0][0][1]
    assert labels[0]=='Check Cart' and not set(labels).intersection(setup[1:])
assert replay([A],entry="menu")[1]==["install"]
for key in [B,A|B]:
    assert not replay([key],entry="menu")[1]
assert not replay([A],entry="menu",bundle=False)[1]
assert replay([],entry="disk")[1]==[21]
for state in range(1,6):
    assert not replay([B],entry="disk",save=state)[1]
assert not replay([],entry="disk",foreign=True)[1]
print("PASS main setup order, missing media, menu confirmation, disk install and save protection")
