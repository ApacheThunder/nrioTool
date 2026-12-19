"""Run linked menu cue generation and ARM7 playback with mocked FIFO and registers."""
from pathlib import Path
from struct import unpack_from
from subprocess import check_output

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_SP

image = Path("nrioTool.nds").read_bytes()
stop = 0x023ff000
events = []

def load(cpu, arm, offset):
    rows = check_output(["arm-none-eabi-nm", f"arm{arm}/nrioTool.elf"], text=True)
    symbols = {f[2]:int(f[0],16) for line in rows.splitlines() if len(f:=line.split())==3}
    start, _, base, size = unpack_from("<4I", image, offset)
    cpu.mem_write(base, image[start:start+size])
    return symbols

def call(cpu, entry):
    cpu.reg_write(UC_ARM_REG_SP, stop-256)
    cpu.reg_write(UC_ARM_REG_LR, stop | 1)
    cpu.emu_start(entry | 1, stop, count=500000)
    assert cpu.reg_read(UC_ARM_REG_PC)==stop

def hook(cpu, pc, size, name):
    events.append((name,cpu.reg_read(UC_ARM_REG_R0),cpu.reg_read(UC_ARM_REG_R1)))
    cpu.reg_write(UC_ARM_REG_R0,1)
    cpu.reg_write(UC_ARM_REG_PC,cpu.reg_read(UC_ARM_REG_LR))

cpu=Uc(UC_ARCH_ARM,UC_MODE_ARM)
cpu.mem_map(0x02000000,0x1000000)
cpu.mem_map(0x037f0000,0x20000)
cpu.mem_map(0x04000000,0x1000)
sym=load(cpu,9,0x20)
arm7=load(cpu,7,0x30)
# Reproduce the ARM7 startup copy from main memory to private WRAM.
cpu.mem_write(arm7["__arm7_start__"], bytes(cpu.mem_read(arm7["__arm7_lma__"],arm7["__bss_start__"]-arm7["__arm7_start__"])))
cpu.mem_write(sym["__bss_start__"],bytes(sym["__bss_end__"]-sym["__bss_start__"]))
for name in ("DC_FlushRange","fifoSendAddress","soundEnable"):
    cpu.hook_add(UC_HOOK_CODE,hook,name,begin=sym[name],end=sym[name])
for name in ("Click","Chime","Chime","Click"):
    call(cpu,sym["_Z13nrioMenu"+name+"v"])
assert [e[0] for e in events]==["DC_FlushRange"]*2+["soundEnable"]+["fifoSendAddress"]*2, events
for i,n in enumerate((4096,640)):
    _,fifo,buf=events[3+i]
    assert fifo==13+i and buf%32==0 and events[i][1:]==(buf,n)
    sample=cpu.mem_read(buf,n)
    assert len(set(sample))>20 and sample[0]==sample[-1]==0
    cpu.reg_write(UC_ARM_REG_R0,buf)
    cpu.reg_write(UC_ARM_REG_R1,i)
    call(cpu,arm7["playMenuSound"])
    ctrl,source,timer,length=unpack_from("<4I",cpu.mem_read(0x04000400+16*i,16))
    assert source==buf and timer==0xfc00 and length==n//4 and ctrl==0x9040004c
    print("PASS",n,"PCM samples, FIFO",fifo,"one-shot channel",i)
