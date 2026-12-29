"""Replay the linked ARM9 FAT image and NAND dump commands with mocked hardware and SD."""
from pathlib import Path
import struct
import subprocess
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP, UC_ARM_REG_PC, UC_ARM_REG_LR

nm = subprocess.check_output(['arm-none-eabi-nm','arm9/nrioTool.elf'],text=True)
symbols = {f[2]:int(f[0],16) for row in nm.splitlines() if len(f:=row.split())==3}
rom = Path('nrioTool.nds').read_bytes()
offset,_,base,size = struct.unpack_from('<4I',rom,32)
stop = 0x023ff000

def replay(case,mode=None):
    raw=mode is not None
    full=mode==1
    sectors=(3300,35,2048)[mode] if raw else 35
    start=4096 if mode==2 else 0
    def text(ptr):
        return bytes(cpu.mem_read(ptr,96)).split(b'\0')[0]

    cpu=Uc(UC_ARCH_ARM,UC_MODE_ARM)
    cpu.mem_map(0x02000000,0x1000000)
    cpu.mem_map(0x01000000,0x8000)
    cpu.mem_write(base,rom[offset:offset+size])
    for flag in ('wasDSi','sdMounted'):
        cpu.mem_write(symbols[flag],b'\1')
    cpu.mem_write(stop+32,struct.pack('<I',2))
    cpu.mem_write(symbols['nrio_sector_capacity'],struct.pack('<I',35))
    cpu.mem_write(stop+80,struct.pack('<I',symbols['guarded_read']|1))
    reads,events,titles=[],[],[]
    def hook(c,pc,n,name):
        a,b,d=[c.reg_read(r) for r in (UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2)]
        val=0
        events.append(name)
        if name=='access':
            val=0xffffffff
            if case=='exists' and (not raw or text(a).endswith((b'nrio_data.bin',b'-001.part'))):
                val=0
            if case=='collision' and ('close' in events if full else reads): val=0
        elif name=='nrio_srl_open':
            c.mem_write(a,struct.pack('<3I',35 if mode==1 else 8192,270336,0x2555d5ec))
            val=1
        elif name=='__errno': val=stop+32
        elif name=='nrio_slot1_allowed': val=int(case!='removed' or not reads)
        elif name=='nrioTool_open_cart_sectors':
            assert not a
            val=stop+64
        elif name=='statvfs':
            c.mem_write(b,struct.pack('<2I3Q',512,512,sectors+2,sectors+2,sectors-1 if case=='space' else sectors+2))
        elif name=='_ZL14CartMenuAcceptv': val=int(case!='back')
        elif name=='malloc': val=0x02600000
        elif name=='opendir': val=stop+64
        elif name=='lseek': val=d; c.reg_write(UC_ARM_REG_R1,0)
        elif name=='write':
            assert a in (5,6) and d==(512 if a==6 else sectors*512)
            val=d-int(case=='write' and a==5)
        elif name=='close': val=int(case=='close' and a==5)
        elif name=='open' and full:
            assert b&0xa00==0xa00
            val=6 if text(a).endswith(b'.rsm') else 5
        elif name=='open':
            val=5
            assert b&0xa00==0xa00 and text(a).endswith(b'.part')
            if raw and case=='exists': assert text(a)==b'sd:/nrioFiles/nrio_data-002.part'
        elif name=='fdopen': val=stop+128
        elif name=='keysDown':
            val=2 if (case=='cancel' and reads) or (case=='verify cancel' and 'fopen' in events) else 0
        elif name=='fopen':
            assert text(a).endswith(b'.part') and text(b)==b'rb'
            val=0 if case=='reopen' else stop+128
        elif name=='fread':
            assert b==512 and d==(32 if events.count('fread')==1 else 3)
            val=d-int(case=='short read')
        elif name=='crc32':
            val=a+d+int(case=='corrupt' and 'fopen' in events)
        elif name in ('guarded_read','nrio_recovery_read'):
            assert start<=a and a+b<=start+sectors
            reads.append((a,b))
            val=int(case!='read')
        elif name=='fwrite':
            assert b==512 and d==reads[-1][1]
            val=d-int(case=='write')
        elif name=='fclose': val=int(case=='close' or (case=='verify close' and 'fopen' in events))
        elif name=='stat': c.mem_write(b+24,struct.pack('<Q',512*(sectors-1 if case=='short' else sectors)))
        elif name=='rename':
            assert text(a).endswith(b'.part') and text(b)==text(a)[:-5]+b'.bin'
            val=int(case=='rename')
        elif name=='_ZL11MessagePagePKcS0_b': titles.append(bytes(c.mem_read(a,48)).split(b'\0')[0])
        elif name=='snprintf':
            fmt=text(d)
            out=b''
            if fmt in (b'%s/%s.bin',b'%s/%s.part',b'%s/%s.rsm',b'%s-%03u',b'%s'):
                first=text(c.reg_read(UC_ARM_REG_R3))
                second=struct.unpack('<I',c.mem_read(c.reg_read(UC_ARM_REG_SP),4))[0]
                out=first if fmt==b'%s' else fmt%(first,second if fmt.endswith(b'03u') else text(second))
            assert len(out)<b
            c.mem_write(a,out+b'\0')
            val=len(out)
        c.reg_write(UC_ARM_REG_R0,val)
        c.reg_write(UC_ARM_REG_PC,c.reg_read(UC_ARM_REG_LR))
    for name in ('opendir','closedir','readdir','write','close','malloc','free','lseek','fsync','nrio_srl_open','nrio_recovery_shutdown','nrio_recovery_read','access','__errno','nrio_slot1_allowed','nrio_slot1_changed','OperationPage',
                 'nrioTool_open_cart_sectors','nrioTool_close_cart_sectors','WorkspaceEnd','statvfs',
                 '_ZL14CartMenuAcceptv','open','fdopen','scanKeys','keysDown','guarded_read',
                 'fwrite','fclose','fopen','fread','crc32','stat','rename','unlink','_ZL11MessagePagePKcS0_b','snprintf'):
        addr=symbols[name]
        cpu.hook_add(UC_HOOK_CODE,hook,name,begin=addr,end=addr)
    cpu.reg_write(UC_ARM_REG_SP,stop-128)
    cpu.reg_write(UC_ARM_REG_LR,stop|1)
    cpu.reg_write(UC_ARM_REG_R0,mode or 0)
    cpu.emu_start(symbols['_ZL8DumpNand12NandDumpMode' if raw else '_ZL11DoImageDumpv']|1,stop,count=200000)
    assert cpu.reg_read(UC_ARM_REG_PC)==stop,(case,events[-8:])
    if raw:
        assert events.count('nrio_recovery_shutdown')==1
        assert events.count('unlink')==int(full and case=='ok'),(mode,case,events[-24:],titles)
        assert ('rename' in events)==(case in ('ok','exists','rename')),(case,events[-10:])
        assert (b'NAND dump complete' in titles)==(case in ('ok','exists')),(case,titles)
        if case in ('ok','exists'):
            if full:
                assert reads==[(0,4),(17,4),(31,4)]*2+[(0,35)]
                assert events.count('fsync')==4
            else:
                assert reads==[(start+i,min(32,sectors-i)) for i in range(0,sectors,32)]
        if case in ('space','back'): assert 'open' not in events
        return
    assert events.count('nrioTool_close_cart_sectors')==int(case!='exists')
    assert ('rename' in events)==(case in ('ok','rename')),(case,events)
    assert (b'FAT backup complete' in titles)==(case=='ok'),(case,titles)
    if case=='ok':
        assert reads==[(0,32),(32,3)] and events.count('fread')==2 and events.count('crc32')==4
    if case in ('space','exists','back'): assert 'open' not in events
    if case in ('read','write','cancel','close','removed'): assert 'unlink' in events
    if case in ('cancel','removed'): assert len(reads)==1
for case in ('ok','back','space','exists','read','write','cancel','close','removed','short','rename','verify cancel','short read','reopen','verify close','corrupt','collision'):
    replay(case)
print('PASS linked FAT backup, exact final chunk, read-only driver, cancellation and SD faults')

for mode in range(3):
    for case in ('ok','back','space','read','write','cancel','close','removed','short','rename','collision'):
        replay(case,mode)
replay('exists',0)
print('PASS linked quick, full and map dumps, stale files, late name collision and I/O faults')
