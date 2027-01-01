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
X=1024
assert "debugMode" not in sym and "UpdateDebugText" not in sym

def replay(keys,dsi=True,foreign=False,emergency=False,sd=True,usb=False,save=0,raw=True,mounted=True,idle=True,map_ok=True,cart_file=False,fs=0,entry="utility",bundle=True,
           guide=6,targets=(),results=(),formatted=True,installed=True,removed=False,fs_checks=(),maps=0,prepared=0,current=False,snapshot=True,finish=True,after_save=0,skip_change=None,remove_at_skip=False):
    fs_checks=iter(fs_checks)
    targets=iter(targets)
    results=iter(results)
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
    c.reg_write(UC_ARM_REG_R0,root if emergency or entry in ("disk","guide","conversion") else 0)
    c.reg_write(UC_ARM_REG_R1,guide if entry in ("guide","conversion") else 0)
    views=[]
    calls=[]
    def text_at(ptr):
        return bytes(c.mem_read(ptr,64)).split(b'\0')[0].decode()
    def hook(u,pc,size,name):
        result=stubs[name]
        if name=="nrio_fat_screen":
            calls.append("check FAT")
        elif name=="nrio_review_pending":
            c.mem_write(c.reg_read(UC_ARM_REG_R1),b"sd:/SNAP002\0")
            c.mem_write(c.reg_read(UC_ARM_REG_R2),b"/Mario Kart DS.SAV\0")
        elif name=="nrio_finish_reviewed":
            calls.append("finish save")
            stubs["_ZN8filemenu12journalStateERA256_c"]=after_save
        elif name=="nrio_game_maps":
            if c.reg_read(UC_ARM_REG_R0):
                calls.append("prepare maps")
                result=prepared
        elif name=="nrio_manual_disk":
            calls.append("preview" if c.reg_read(UC_ARM_REG_R2) else "commit")
            result=next(results)
        elif name=="nrioTool_check_report_filesystem":
            result=next(fs_checks,2)
        elif name=="nrio_setup_target_for":
            result=next(targets)
        elif name=="nrio_guided_recovery":
            if entry=="conversion" and removed: stubs["nrio_slot1_changed"]=1
            calls.append(c.reg_read(UC_ARM_REG_R0))
            result=next(results)
        elif name in ("nrio_backup_browser","nrio_file_browser","nrio_snapshot_menu","nrioTool_export_recovery",
                      "_ZL8DumpNand12NandDumpMode","nrioTool_quick_format","_Z7DoErrorPKcb"):
            calls.append(name)
            if removed: stubs["nrio_slot1_changed"]=1
        elif name=="_ZL17DoStorageRecoveryi":
            calls.append(("block",c.reg_read(UC_ARM_REG_R0)))
        elif name=="DrawPicker":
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
            if title=="Continue without saving?":
                if skip_change is not None:
                    stubs["_ZN8filemenu12journalStateERA256_c"]=skip_change
                if remove_at_skip:
                    stubs["nrio_slot1_changed"]=1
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
            if entry=="conversion": result=next(results)
        c.reg_write(UC_ARM_REG_R0,int(result))
        c.reg_write(UC_ARM_REG_PC,c.reg_read(UC_ARM_REG_LR))
    stubs=dict(nrio_fat_screen=0,LoadTopScreen=0,WorkspaceEnd=0,DrawPicker=0,nrio_slot1_allowed=not foreign,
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
    if entry=="dumps":
        stubs.update(_ZL17DoStorageRecoveryi=0)
    if entry in ("guide","conversion"):
        stubs.update(nrio_review_pending=snapshot,nrio_finish_reviewed=finish,nrio_manual_disk=0,nrio_setup_target_for=0,nrio_guided_recovery=0,nrio_file_browser=0,nrio_backup_browser=0,
                     nrio_snapshot_menu=0,nrioTool_export_recovery=0,_ZL8DumpNand12NandDumpMode=0,
                     nrioTool_quick_format=formatted,nrio_game_maps=maps,nrio_current_menu=current,_Z7DoErrorPKcb=0,
                     nrioTool_check_report_filesystem=2,nrio_open_cart_view=1,nrio_recovery_shutdown=0,
                     _Z15InstallXuluMenuv=installed)
    for name in stubs:
        c.hook_add(UC_HOOK_CODE,hook,name,begin=sym[name],end=sym[name])
    start={"dumps":"_ZL11RunDumpMenuv","conversion":"_ZL14RunGuidedSetupPKc22nrio_recovery_followup","guide":"_ZL13RunSetupGuidePKc22nrio_recovery_followup","utility":"_ZL14RunUtilityMenuPKc","main":"_ZL8MainMenuv",
           "menu":"_ZL15MainInstallMenuv","disk":"_ZL14RunDiskInstallPKcb"}[entry]
    c.emu_start(sym[start]|1,stop,count=500000)
    assert not keys and c.reg_read(UC_ARM_REG_PC)==stop,(views,keys)
    return views,calls

home=['Check Cart','XuluMenu','XuluDisk Manager','Saves','Diagnostics','Recovery','More tools']
assert replay([B])[0][0][1]==home
for i,name in enumerate(home[1:],1):
    views,calls=replay([DOWN]*i+[A,B,B])
    assert not calls and views[-2][0]==name and views[-1][0]=="Utility Menu",views
    if name in ("XuluMenu","XuluDisk Manager"):
        assert any(title=="XuluMenu and XuluDisk" and "uDisk 1.45" in body and
                   "Back up files" in body and "erases files and saves" in body
                   for title,body,_ in views)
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
info,calls=replay([A],entry="menu")
assert calls==["install"]
assert "uDisk 1.45" in info[0][1] and "No firmware update needed" in info[-1][1]
for key in [B,A|B]:
    assert not replay([key],entry="menu")[1]
assert not replay([A],entry="menu",bundle=False)[1]
assert replay([],entry="disk")[1]==[21]
for state in range(1,6):
    assert not replay([B],entry="disk",save=state)[1]
assert not replay([],entry="disk",foreign=True)[1]
print("PASS main setup order, missing media, menu confirmation, disk install and save protection")

# Replay the actual ARM9 guide and mock only physical operations and input.
guide_next=[DOWN]*4+[A]
browser="nrio_file_browser"
format_cart="nrioTool_quick_format"
def guided(presses,**options):
    return replay(presses,entry="guide",**options)
for i,tool in enumerate(("nrio_backup_browser","nrio_snapshot_menu","nrioTool_export_recovery","_ZL8DumpNand12NandDumpMode")):
    assert guided([DOWN]*i+[A,B],guide=7)[1]==[tool]
assert guided([A],guide=7,removed=True)[1]==["nrio_backup_browser"]
assert guided([],sd=False)[1]==[]
assert guided([],foreign=True)[1]==[]
for flags in [dict(guide=8),dict(targets=[0])]:
    screens,ops=guided([B],**flags)
    assert not ops and "Manual setup / recovery" in screens[-1][1]
    screens,ops=guided(guide_next+[B],**flags)
    assert not ops and screens[-1][0]=="Manual setup"
    assert {"Advanced NAND tools","Recover unbootable cart","XuluDisk Manager",
            "Manual XuluDisk review","uDisk setup / format","Install XuluMenu",
            "Restore with File Browser"} <= set(screens[-1][1])
manual=guide_next+[DOWN]*3+[A]
assert guided(manual+[B],guide=8,results=[0])[1]==["preview"]
assert guided(manual+[B,B],guide=8,results=[10])[1]==["preview"]
assert guided(manual+[A],guide=8,fs=2,results=[10,9])[1]==["preview","commit"]
assert guided(manual+[A,B],guide=8,results=[10,0])[1]==["preview","commit"]
assert guided(manual+[B,B],guide=8,save=1)[1]==[]
assert guided(guide_next+[DOWN]*5+[A,A,B,B],guide=8)[1]==["install"]
assert guided(guide_next+[DOWN]*6+[A,B],guide=8)[1]==[browser]
print("PASS manual access, firmware review, cancellation, save protection, menu and file restoration")
assert guided(guide_next+[A,A,A],guide=7)[1]==["install",browser]
assert guided(guide_next+[A,B],guide=7)[1]==[]
assert guided(guide_next+[A,A],guide=7,installed=False)[1]==["install"]
assert guided(guide_next+[B],guide=7,save=1)[1]==[]
assert guided(guide_next+[A,A],guide=7,maps=1,current=True)[1]==["prepare maps",browser]
assert guided(guide_next+[B],guide=7,maps=1)[1]==[]
assert guided(guide_next+[A],guide=7,maps=1,prepared=4)[1]==["prepare maps"]
assert guided(guide_next+[A,B],guide=7,maps=1,save=1)[1]==[]
assert guided(guide_next+[A,A,A,A,A],targets=[4,4],maps=1)[1]==[format_cart,"prepare maps","install",browser]
assert guided(guide_next+[A,A,A,A],targets=[4,4])[1]==[format_cart,"install",browser]
assert guided(guide_next+[A],targets=[4,4],formatted=False)[1]==[format_cart]
assert guided(guide_next+[A],targets=[4,0])[1]==["_Z7DoErrorPKcb"]
assert guided(guide_next+[A],targets=[3,3],results=[0])[1]==[20]
assert guided(guide_next+[A,B],targets=[3,3],results=[10])[1]==[20]
assert guided(guide_next+[A,A],targets=[3,3,3],results=[10,0])[1]==[20,22]
assert guided(guide_next+[A,B],targets=[2,2,4],results=[9])[1]==[8]
assert guided(guide_next+[A,A,A,A],targets=[2,2],results=[9],fs_checks=[2,2,0])[1]==[8,"install",browser]
assert guided(guide_next+[A],targets=[4],fs_checks=[2,0])[1]==["_Z7DoErrorPKcb"]
assert guided(guide_next+[A]*7,targets=[1,1,3,3,3,4,4],results=[9,10,9])[1]==[0,20,22,format_cart,"install",browser]
print('PASS ARM9 guided backup, safe-mode patch, disk review, stock update, format, menu, restore and safe exits')
for pending in (1,2):
    flags=dict(guide=7,save=pending,maps=1,current=True)
    steps=guide_next+[A]
    assert guided(steps+[B],**flags)[1]==[]
    assert guided(steps+[B],snapshot=False,**flags)[1]==[]
    assert guided(steps+[A,B],finish=False,**flags)[1]==["finish save"]
    assert guided(steps+[A,B],after_save=pending,**flags)[1]==["finish save"]
    assert guided(steps+[A,B],**flags)[1]==["finish save","prepare maps"]
    for verified in (False,True):
        assert guided(steps+[X,B],snapshot=verified,**flags)[1]==[]
        screens,ops=guided(steps+[X,A,B],snapshot=verified,**flags)
        assert ops==["prepare maps"] and any(v[0]=="Save still pending" for v in screens)
        assert guided(steps+[X,A],snapshot=verified,remove_at_skip=True,**flags)[1]==[]
        assert guided(steps+[X,A],snapshot=verified,skip_change=3-pending,**flags)[1]==["_Z7DoErrorPKcb"]
    assert guided(steps+[A,X,A,B],finish=False,after_save=pending,**flags)[1]==["finish save","prepare maps"]
    assert guided(steps+[A,X,A],finish=False,after_save=3,**flags)[1]==["finish save","_Z7DoErrorPKcb"]
    assert guided(steps+[A,X,A,B],after_save=pending,**flags)[1]==["finish save","prepare maps"]
    assert guided(guide_next+[X,A,A,A,B],guide=7,save=pending,snapshot=False)[1]==["install"]
    assert guided(manual+[X,A,A],guide=8,save=pending,snapshot=False,results=[10,9])[1]==["preview","commit"]
    assert guided(steps+[A|X],snapshot=False,**flags)[1]==[]
print("PASS confirmed skip, preserved pending state, file and firmware reviews, cancellation and cart changes")
print("PASS standard and banked finish, cancel, backup failure and rechecking journal before game maps")

assert guided([DOWN]*6+[A],guide=7)[1]==["check FAT"]
assert guided([DOWN]*5+[A],guide=8)[1]==["check FAT"]
assert replay([DOWN]*4+[A,UP,A,B,B])[1]==["check FAT"]
print("PASS guided and diagnostic filesystem checker entry points")

# Check Cart direct-boot review, then conversion, then filesystem recheck.
def conversion(keys,results=(),**options):
    return replay(keys,entry="conversion",guide=1,results=results,**options)[1]

assert conversion([B])==[]
assert conversion([A],[0])==[16]
assert conversion([A],[10],removed=True)==[16]
assert conversion([A],[10,0])==[16,14]
assert conversion([A,B],[10,2],fs_checks=[0])==[16,14]
assert conversion([A,DOWN,A,A,A],[10,2],fs_checks=[0])==[16,14,"install",browser]
assert conversion([A],[10,2],fs_checks=[1])==[16,14,"_Z7DoErrorPKcb"]
assert conversion([A,B],[10,2],fs_checks=[2,2])==[16,14]
assert conversion([A,A,A,A,A],[10,2],fs_checks=[2,2])==[16,14,format_cart,"install",browser]
print("PASS direct-boot preview, removal, cancel, format and menu setup")

# Every visible operation on the dump pages must be non-destructive to the cartridge.
views,calls=replay([A,RIGHT,B],entry="dumps")
assert calls==[("block",2)]
labels=set(label for _,rows,_ in views for label in rows)
assert {"Dump block 0","Back up SRAM (read only)","Save snapshot (read only)","Dump main SRL",
        "Dump FAT sector 0","Dump FAT image","Dump uDisk map area","Export recovery bundle",
        "Dump banner","Quick NAND sample (3300)","Full NAND dump to DSi SD"} <= labels,labels
assert not any("restore" in label.lower() for label in labels)
labels=replay([B],entry="dumps",sd=False,dsi=False)[0][0][1]
assert "Dump block 0" not in labels and "Dump FAT image" not in labels
print("PASS dump shortcuts, block 0 dispatch, storage detection and restore separation")
