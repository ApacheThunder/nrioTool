"""Exercise linked legacy volume callbacks using a private DS-Linker dump."""
import struct, subprocess, sys, zlib
from pathlib import Path
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0,
    UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP)
sym={f[2]:int(f[0],16) for line in subprocess.check_output(
    ["arm-none-eabi-nm","arm9/nrioTool.elf"],text=True).splitlines() if len(f:=line.split())==3}
image=Path("nrioTool.nds").read_bytes()
off,_,base,size=struct.unpack_from("<4I",image,32)
cpu=Uc(UC_ARCH_ARM,UC_MODE_ARM)
cpu.mem_map(0x02000000,0x1000000)
cpu.mem_map(0x01000000,0x8000)
cpu.mem_write(base,image[off:off+size])
cpu.mem_write(sym['__bss_start__'],bytes(sym['__bss_end__']-sym['__bss_start__']))
stop=0x023ff000
heap=0x02500000
dump=Path(sys.argv[1]).read_bytes()
regs=[UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3]
def mock(c,pc,size,name):
    global heap
    a,b,d=[c.reg_read(r) for r in regs[:3]]
    result=0
    if name=='realloc': result=a
    elif name in ('malloc','calloc'):
        result=heap
        heap+=((a*b if name=='calloc' else a)+15)&~15
        assert heap<0x02ff0000
    elif name=='nrio_slot1_allowed': result=1
    elif name=='nrio_open_cart_view':
        assert a==0
        c.mem_write(b,struct.pack('<III',0x400000,0,0x2555d5ec))
        result=1
    elif name=='nrio_recovery_pages_per_block': result=128
    elif name=='nrio_recovery_read':
        data=dump[a*512:(a+b)*512]
        if len(data)!=b*512:
            c.reg_write(UC_ARM_REG_R0,0)
            c.reg_write(UC_ARM_REG_PC,c.reg_read(UC_ARM_REG_LR))
            return
        c.mem_write(d,data)
        result=1
    elif name=='nrio_update_crc32':
        result=zlib.crc32(c.mem_read(b,d),a^0xffffffff)^0xffffffff
    elif name=='AddDevice': result=5
    c.reg_write(UC_ARM_REG_R0,result)
    c.reg_write(UC_ARM_REG_PC,c.reg_read(UC_ARM_REG_LR))
for name in ('realloc','calloc','malloc','free','nrio_slot1_allowed','nrio_cart_probe_is_foreign',
             'nrio_open_cart_view','cardReadDumpSector','nrio_recovery_pages_per_block',
             'nrio_recovery_read','nrio_update_crc32','AddDevice','RemoveDevice','nrio_recovery_shutdown'):
    cpu.hook_add(UC_HOOK_CODE,mock,name,begin=sym[name],end=sym[name])
def call(name,*args):
    for r,v in zip(regs,args): cpu.reg_write(r,v)
    cpu.reg_write(UC_ARM_REG_LR,stop|1)
    cpu.reg_write(UC_ARM_REG_SP,stop-512)
    cpu.emu_start(sym[name]|1,stop,count=10000000)
    assert cpu.reg_read(UC_ARM_REG_PC)==stop,name
    return cpu.reg_read(UC_ARM_REG_R0)
def text(ptr):return bytes(cpu.mem_read(ptr,64)).split(b'\0')[0]
r,it,path,name,fd,data=[0x02400000+1024*i for i in range(6)]
cpu.mem_write(it,struct.pack('<II',5,it+32))
recent=len(dump)>=0x11700000
assert text(call('nrio_legacy_mount'))==(b'Snapshot' if recent else b'Older copy')
cpu.mem_write(path,b'legacy:/\0')
assert call('open_dir',r,it,path)==it
names=[]
while call('next_dir',r,it,name,0)==0:
    names.append(text(name))
assert b'DSYSTEM' in names and len(names)==10+int(recent),names
assert call('close_dir',r,it)==0
cpu.mem_write(path,b'legacy:/dsystem/global.ini\0')
assert call('open_file',r,fd,path,1)==0xffffffff
assert call('open_file',r,fd,path,0)==0
for step in [511,1053]:
    assert call('seek_file',r,fd,0,0)==0
    buf=b''
    while (n:=call('read_file',r,fd,data,step)):
        assert n<=step
        buf+=bytes(cpu.mem_read(data,n))
    assert buf==dump[0x1798000:0x1798000+1053]
call('close_file',r,fd)
cpu.mem_write(path,b'legacy:/DSYSTEM/NRIO.DAT\0')
if recent:
    assert call('open_file',r,fd,path,0)==0
    call('close_file',r,fd)
    for alias in [b'POKEM~01.SAV',b'Pokemon Ranger Shadows of Almia.sav']:
        cpu.mem_write(path,b'legacy:/SAV/'+alias+b'\0')
        assert call('open_file',r,fd,path,0)==0
        assert call('read_file',r,fd,data,262144)==262144
        assert bytes(cpu.mem_read(data,262144))==dump[0x115c0000:0x11600000]
        assert call('nrio_legacy_used_one_fat')
        call('close_file',r,fd)
else:
    assert call('open_file',r,fd,path,0)==0xffffffff
call('nrio_legacy_unmount')
print('PASS linked legacy snapshot device, listing, seek, repeated copy, denied write and broken chain')
