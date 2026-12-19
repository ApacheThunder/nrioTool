"""Replay linked ARM9 cart setup and the ARM7 libnds codec decision with mock cart bytes."""
from pathlib import Path
from struct import pack,unpack_from
from subprocess import check_output
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR,UC_ARM_REG_PC,UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_SP

for flags in [1,0]:
 d=Path(__file__).resolve().parents[1]
 image=(d/'nrioTool.nds').read_bytes()
 cpu=Uc(UC_ARCH_ARM,UC_MODE_ARM)
 for where,length in [(0x01000000,0x8000),(0x02000000,0x1000000),(0x037f0000,0x20000),(0x04000000,0x5000)]:
    cpu.mem_map(where,length)
 def load(arm,offset):
    rows=check_output(['arm-none-eabi-nm',d/f'arm{arm}/nrioTool.elf'],text=True)
    start,_,base,n=unpack_from('<4I',image,offset)
    cpu.mem_write(base,image[start:start+n])
    return {f[2]:int(f[0],16) for l in rows.splitlines() if len(f:=l.split())==3}
 s=load(9,32); a=load(7,48)
 cpu.mem_write(a['__arm7_start__'],bytes(cpu.mem_read(a['__arm7_lma__'],a['__bss_start__']-a['__arm7_start__'])))
 cpu.mem_write(s['wasDSi'],b'\1');cpu.mem_write(a['__dsimode'],b'\1')
 app=bytearray(image[:4096]);app[0x1bf]=flags
 cpu.mem_write(0x02ffe000,bytes(app));cpu.mem_write(0x02fffe00,image[:352])
 calls=[]
 def hook(u,pc,size,name):
    result=0
    if name=='cardInit':
        buf=u.reg_read(UC_ARM_REG_R0)
        calls.append(buf)
        u.mem_write(buf,b'FAKECART'+pack('<I',1234)+b'DSGB'+bytes(0x3b4-16))
    elif name=='InitCartNandReadMode':
        assert u.reg_read(UC_ARM_REG_R0)==1234
    elif name=='nrio_slot1_allowed': result=1
    elif name in ('tonccpy','memcpy'):
        result=u.reg_read(UC_ARM_REG_R0)
        u.mem_write(result,bytes(u.mem_read(u.reg_read(UC_ARM_REG_R1),u.reg_read(UC_ARM_REG_R2))))
    u.reg_write(UC_ARM_REG_R0,result)
    u.reg_write(UC_ARM_REG_PC,u.reg_read(UC_ARM_REG_LR))
 for n in ('cardInit','nrio_slot1_allowed','InitCartNandReadMode','tonccpy','memcpy','_Z6DoWaiti.part.0','nrio_note_rom_probe'):
    if n in s: cpu.hook_add(UC_HOOK_CODE,hook,n,begin=s[n],end=s[n])
 def run(pc):
    end=0x023ef000
    cpu.reg_write(UC_ARM_REG_LR,end|1)
    cpu.reg_write(UC_ARM_REG_SP,end-128)
    cpu.emu_start(pc|1,end,count=100000)
    assert cpu.reg_read(UC_ARM_REG_PC)==end
    return cpu.reg_read(UC_ARM_REG_R0)
 before=run(a['cdcIsAvailable'])
 cpu.reg_write(UC_ARM_REG_R0,1);cpu.reg_write(UC_ARM_REG_R1,0)
 assert run(s['_Z8CardInitbb'])==0
 after=run(a['cdcIsAvailable'])
 assert before==flags and after==before
 assert len(calls)==1 and calls[0]%32==0
 assert cpu.mem_read(0x02ffe000,4096)==app
 assert cpu.mem_read(0x02fffe00,352)==image[:352]
 print("PASS cart header isolation, ARM7 codec flag",flags)
