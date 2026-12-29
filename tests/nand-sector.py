"""Replay linked ARM9 sector reads against synthetic Slot-1 register values."""
from pathlib import Path
import struct
import subprocess
import sys

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC

def run(elf, rom):
    nm=subprocess.check_output(['arm-none-eabi-nm',elf],text=True)
    symbols={w[2]:int(w[0],16) for line in nm.splitlines() if len(w:=line.split())==3}
    image=Path(rom).read_bytes()
    off,_,base,size=struct.unpack_from('<4I',image,32)
    def sector(align, fail):
        u=Uc(UC_ARCH_ARM,UC_MODE_ARM)
        u.mem_map(0x02000000,0x400000)
        u.mem_map(0x04000000,0x2000)
        u.mem_map(0x04100000,0x2000)
        u.mem_write(base,image[off:off+size])
        dst=0x023f0000+align
        u.mem_write(dst-1,b'\xcc'*514)
        stop=0x023ff000
        count=0
        words=0
        data=bytes((i*31+41)%256 for i in range(512))

        def step(c,pc,size,unused):
            nonlocal words,count
            count+=1
            ok=True
            if pc==symbols['wait_ready']:
                if c.mem_read(0x040001a8,1)==b'\xd0':
                    ok=words!=fail
                    if ok:
                        c.mem_write(0x04100010,data[words*4:words*4+4])
                        words+=1
            elif pc not in (symbols['wait_idle'],symbols['nrio_slot1_allowed']):
                return
            c.reg_write(UC_ARM_REG_R0,int(ok))
            c.reg_write(UC_ARM_REG_PC,c.reg_read(UC_ARM_REG_LR))
        u.hook_add(UC_HOOK_CODE,step)
        for reg,value in [(UC_ARM_REG_R0,2),(UC_ARM_REG_R1,dst),(UC_ARM_REG_SP,stop-128),(UC_ARM_REG_LR,stop|1)]:
            u.reg_write(reg,value)
        u.emu_start(symbols['nand_read_sector']|1,stop,count=20000)
        assert u.reg_read(UC_ARM_REG_PC)==stop
        assert u.reg_read(UC_ARM_REG_R0)==(fail==128)
        assert words==fail
        assert u.mem_read(dst-1,514)==b'\xcc'+data[:words*4]+b'\xcc'*(513-words*4)
        return count

    for align in range(4):
        for fail in (0,64,127):
            sector(align,fail)
        print('PASS alignment',align,'ARM instructions with mocked polling',sector(align,128))

if __name__=='__main__':
    run(*(sys.argv[1:] or ['arm9/nrioTool.elf','nrioTool.nds']))
