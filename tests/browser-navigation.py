"""Replay the linked browser against two fake drives without writing files."""
import struct
import subprocess
from pathlib import Path
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_SP

nm=subprocess.check_output(["arm-none-eabi-nm","arm9/nrioTool.elf"],text=True)
sym={w[2]:int(w[0],16) for row in nm.splitlines() if len(w:=row.split())==3}
image=Path("nrioTool.nds").read_bytes()
off,_,base,size=struct.unpack_from("<4I",image,32)
c=Uc(UC_ARCH_ARM,UC_MODE_ARM)
c.mem_map(0x02000000,0x1000000)
c.mem_map(0x01000000,0x8000)
c.mem_write(base,image[off:off+size])
c.mem_write(sym["__bss_start__"],bytes(sym["__bss_end__"]-sym["__bss_start__"]))
stop=0x023ff000
volumes=0x02380000
c.mem_write(volumes+16,b"sd:/\0SD\0cart:/\0N-Card\0")
c.mem_write(volumes,struct.pack("<4I",volumes+16,volumes+21,volumes+24,volumes+31))
c.reg_write(UC_ARM_REG_SP,stop-256)
c.reg_write(UC_ARM_REG_LR,stop|1)
c.reg_write(UC_ARM_REG_R0,volumes)
c.reg_write(UC_ARM_REG_R1,2)
c.reg_write(UC_ARM_REG_R2,0)
down,up,right,a,b,r,touch,y=128,64,16,1,2,256,4096,2048
x=1024
steps=iter([right,down,x,down,down,down,b,(90,176),(200,12),a,b,r,r,(48,45),(48,45),b,(230,14),y])
legacy=False
views=[]
menus=[]
heap=volumes+4096
def string(at):
    return bytes(c.mem_read(at,256)).split(b"\0")[0]
def intercept(u,pc,size,name):
    global entry,heap,key
    p=c.reg_read(UC_ARM_REG_R0)
    out=0
    if name=="opendir":
        path=string(p)
        entry=iter([b"Dir%d"%i for i in range(9)] if path==b"sd:/" or path==b"legacy:/" else [])
        out=1
    elif name=="readdir":
        leaf=next(entry,None)
        if leaf:
            out=volumes+512
            c.mem_write(out,bytes(4)+b"\4"+leaf+b"\0")
    elif name=="stat": out=0xffffffff
    elif name=="__errno": out=volumes+800
    elif name in ("realloc","strdup"):
        out=heap
        heap+=512
        if name=="strdup": c.mem_write(out,string(p)+b"\0")
    elif name=="DrawBrowser":
        path=string(struct.unpack("<I",c.mem_read(p+12,4))[0])
        tab,tabs,n,selected=struct.unpack("<4I",c.mem_read(p+68,16))
        assert tabs==2
        menu=c.reg_read(UC_ARM_REG_R1)
        if menu:
            labels=struct.unpack("<7I",c.mem_read(menu,28))
            count,focus=struct.unpack("<II",c.mem_read(menu+28,8))
            assert [string(ptr) for ptr in labels[:count]]==([b"Copy folder"] if legacy else [b"Copy folder",b"Rename",b"Delete"])
            assert selected==7
            menus.append(focus)
        else:
            views.append((path,tab,n,selected))
    elif name=="scanKeys": key=next(steps)
    elif name=="keysDown": out=touch if isinstance(key,tuple) else key
    elif name=="touchRead": c.mem_write(p,struct.pack("<6H",0,0,*key,0,0))
    c.reg_write(UC_ARM_REG_R0,out)
    c.reg_write(UC_ARM_REG_PC,c.reg_read(UC_ARM_REG_LR))
for name in ("opendir","readdir","closedir","stat","free","free_bytes","__errno","qsort","strdup","realloc",
             "DrawBrowser","scanKeys","keysDown","touchRead","keysHeld","swiWaitForVBlank",
             "WorkspaceEnd","nrio_slot1_changed"):
    c.hook_add(UC_HOOK_CODE,intercept,name,begin=sym[name],end=sym[name])
c.emu_start(sym["browse"]|1,stop,count=500000)
root=lambda pos:(b"sd:/",0,9,pos)
cart=(b"cart:/",1,0,0)
assert views==[root(0),root(6),root(7),root(7),root(7),(b"sd:/Dir7",0,0,0),root(7),cart,root(7),
               root(6),(b"sd:/Dir6",0,0,0),root(6),cart],views
assert menus==[0,1,2,0,0],menus
assert c.reg_read(UC_ARM_REG_PC)==stop
print("PASS ARM9 browser paging, folder entry, parent cursor, drive switch, touch and exit")

# The recovery tab shares paging and folders, with no mutating actions.
legacy=True
c.mem_write(volumes+24,b"legacy:/\0Snapshot\0")
c.mem_write(volumes+12,struct.pack("<I",volumes+33))
for reg,val in [(UC_ARM_REG_SP,stop-256),(UC_ARM_REG_LR,stop|1),(UC_ARM_REG_R0,volumes),
                (UC_ARM_REG_R1,2),(UC_ARM_REG_R2,0)]:
    c.reg_write(reg,val)
views.clear()
menus.clear()
steps=iter([right,down,x,b,8,(150,176),a,b,r,r,y])
c.emu_start(sym["browse"]|1,stop,count=500000)
assert c.reg_read(UC_ARM_REG_PC)==stop
assert menus==[0],menus
assert views[0]==(b"legacy:/",1,9,0) and views[-2]==root(0),views
assert (b"legacy:/Dir7",1,0,0) in views and views[-1]==(b"legacy:/",1,9,7),views
print('PASS legacy tab, read-only folder menu, blocked New, SD switching and cursor')

# The fifth browse argument requests a read-only backup of a modern cart.
c.mem_write(volumes+24,b"cart:/\0N-Card\0")
c.mem_write(volumes+12,struct.pack("<I",volumes+31))
c.mem_write(stop-256,struct.pack("<I",1))
for reg,val in [(UC_ARM_REG_SP,stop-256),(UC_ARM_REG_LR,stop|1),(UC_ARM_REG_R0,volumes),
                (UC_ARM_REG_R1,2),(UC_ARM_REG_R2,0)]:
    c.reg_write(reg,val)
views.clear()
steps=iter([8,(150,176),r,y])
c.emu_start(sym["browse"]|1,stop,count=500000)
assert c.reg_read(UC_ARM_REG_PC)==stop and views[0]==cart and views[-1]==root(0),views
print("PASS guided backup opens the cart read only, blocks New and switches to SD")
