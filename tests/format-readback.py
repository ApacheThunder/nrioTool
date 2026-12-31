"""Replay the linked format UI with a mocked writer and logical sector reader."""
from pathlib import Path
import struct
import subprocess
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
                               UC_ARM_REG_PC, UC_ARM_REG_SP, UC_ARM_REG_LR)

symbols = {w[2]: int(w[0],16) for line in subprocess.check_output(
    ["arm-none-eabi-nm","arm9/nrioTool.elf"],text=True).splitlines() if len(w:=line.split())==3}
image=Path("nrioTool.nds").read_bytes()
off,_,base,n=struct.unpack_from("<4I",image,32)
stop,interface,buf=0x23f0000,0x23f1000,0x23f2000
symbols["read_sector"]=interface+64
sectors=62*(31*256-64)
regs=(UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3)


def replay(mode, fault):
    cpu=Uc(UC_ARCH_ARM,UC_MODE_ARM)
    cpu.mem_map(base,0x1000000)
    cpu.mem_write(base,image[off:off+n])
    cpu.mem_write(interface+16,struct.pack("<I",symbols["read_sector"]|1))

    def call(name,*args):
        for reg,arg in zip(regs,args):
            cpu.reg_write(reg,arg)
        cpu.reg_write(UC_ARM_REG_SP,stop-128)
        cpu.reg_write(UC_ARM_REG_LR,stop|1)
        cpu.emu_start(symbols[name]|1,stop,count=500000)
        assert cpu.reg_read(UC_ARM_REG_PC)==stop
        return cpu.reg_read(UC_ARM_REG_R0)

    sectors=4023552 if mode=="fat32" else 488064
    small=mode=="quick32"
    kib=16 if mode in ("full16","fat32") else 32 if small else 64
    builder="aligned_32k" if small != (fault=="wrong size") else "volume"
    if kib==16 and fault!="wrong size":
        assert call("udisk_build_aligned_boot_sector",32,sectors,buf,buf+512)
    else:
        assert call("udisk_build_"+builder+"_boot_sector",sectors,buf,buf+512)
    boot=cpu.mem_read(buf,512)
    if fault=="damaged":
        boot[511]=0
    events=[]

    def hook(c,pc,size,name):
        a,b,d,e=(c.reg_read(reg) for reg in regs)
        result=1
        if name=="nrio_srl_open":
            c.mem_write(a,struct.pack("<III",0x400000 if mode=="fat32" else 0x80000,0,0x1514daec))
        elif name=="nrio_pick_format_size":
            result=kib
        elif name=="nrio_udisk_confirm":
            title=bytes(c.mem_read(a,32)).split(b'\0')[0]
            assert f"{kib} KiB".encode() in title, title
            if mode=="fat32": assert b"FAT32" in title
            result=int(fault!="cancel")
        elif name.startswith("udisk_native_"):
            assert name=="udisk_native_cluster_format"
            events.append("write")
            c.mem_write(e,struct.pack("<4I",5,0,0,sectors))
            result=int(fault!="write")
        elif name=="nrio_recovery_shutdown":
            events.append("shutdown")
        elif name=="nrioTool_open_cart_sectors":
            assert not a
            events.append("open")
            result=0 if fault=="open" else interface
        elif name=="read_sector":
            assert a==0 and b==1
            events.append("read")
            c.mem_write(d,bytes(boot))
            result=int(fault!="read")
        elif name=="nrioTool_close_cart_sectors":
            events.append("close")
        c.reg_write(UC_ARM_REG_R0,result)
        c.reg_write(UC_ARM_REG_PC,c.reg_read(UC_ARM_REG_LR))

    for name in ("consoleClear","puts","printf","WorkspaceAt","nrio_srl_open","format_plan",
                 "nrio_udisk_confirm","nrio_recovery_shutdown","nrio_udisk_wait_back",
                 "MenuProgressCancel","nrio_pick_format_size","udisk_native_cluster_format","nrioTool_open_cart_sectors","read_sector",
                 "nrioTool_close_cart_sectors"):
        cpu.hook_add(UC_HOOK_CODE,hook,name,begin=symbols[name],end=symbols[name])
    ok=call("nrioTool_"+("full" if mode.startswith("full") else "quick")+"_format",0)
    assert ok==(fault=="ok"),(mode,fault,events)
    expected=[] if fault=="cancel" else ["write"]
    expected.append("shutdown")
    if fault not in ("cancel","write"):
        expected.append("open")
        if fault!="open":
            expected.extend(["read","close"])
    assert events==expected,(mode,fault,events)


for mode in ("quick","full","quick32","full16","fat32"):
    for fault in ("ok","cancel","write","open","read","wrong size","damaged"):
        replay(mode,fault)
    print("PASS",mode,"format routing, cancel, logical readback and mismatch handling")
