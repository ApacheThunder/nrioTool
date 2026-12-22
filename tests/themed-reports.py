"""Run linked console cursor code and both themed output paths. Mock display hardware."""
from pathlib import Path
from unicorn import Uc,UC_ARCH_ARM,UC_MODE_ARM,UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_SP
import struct,subprocess

elf='arm9/nrioTool.elf'
sym={f[2]:int(f[0],16) for line in subprocess.check_output(['arm-none-eabi-nm',elf],text=True).splitlines() if len(f:=line.split())==3}
rom=Path('nrioTool.nds').read_bytes()
off,_,base,size=struct.unpack_from('<4I',rom,32)
cpu=Uc(UC_ARCH_ARM,UC_MODE_ARM)
for a,n in [(0x02000000,0x1000000),(0x04000000,0x10000),(0x05000000,0x10000),(0x06000000,0x300000)]:
    cpu.mem_map(a,n)
cpu.mem_write(base,rom[off:off+size])
cpu.mem_write(sym['__bss_start__'],bytes(sym['__bss_end__']-sym['__bss_start__']))
stop=0x023ff000
renders=[]
def mock(c,pc,size,name):
    a,b,n=(c.reg_read(r) for r in [UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2])
    value=0
    if name=='bgInit_call': value=a
    if name=='bgInitSub_call': value=a+4
    if name=='bgGetGfxPtr': value=0x06004000 if a<4 else 0x06204000
    if name=='dmaCopy':
        pixels=bytes(c.mem_read(a,n))
        c.mem_write(b,pixels)
        if n==256*192: renders.append((b,pixels))
    if name=='__getreent': value=stop+256
    c.reg_write(UC_ARM_REG_R0,value)
    c.reg_write(UC_ARM_REG_PC,c.reg_read(UC_ARM_REG_LR))
for k in ['dmaCopy','bgGetGfxPtr','bgInit_call','bgInitSub_call','consoleLoadFont','__getreent','setvbuf',
          'swiWaitForVBlank','DC_FlushRange','scanKeys']:
    cpu.hook_add(UC_HOOK_CODE,mock,k,begin=sym[k],end=sym[k])
def call(name,arg=0):
    cpu.reg_write(UC_ARM_REG_SP,stop-512)
    cpu.reg_write(UC_ARM_REG_LR,stop|1)
    cpu.reg_write(UC_ARM_REG_R0,arg)
    try: cpu.emu_start(sym[name]|1,stop,count=20000000)
    except Exception:
        print(name,hex(cpu.reg_read(UC_ARM_REG_PC)))
        raise
    assert cpu.reg_read(UC_ARM_REG_PC)==stop,(name,hex(cpu.reg_read(UC_ARM_REG_PC)))
def write(msg):
    for ch in msg: call('consolePrintChar',ord(ch))
call('BootSplashInit')
renders.clear()
for top in (False,True):
    call('SelectTopConsole' if top else 'SelectBotConsole')
    write('Check Cart\n\n> Continue\nB Back')
    call('nrioUiWait')
    assert len(renders)==1, (top,len(renders))
    dest,data=renders.pop()
    assert dest==(0x06004000 if top else 0x06204000)
    assert data[0]==6 and data[27*256+14]==6
    call('nrioUiWait')
    assert not renders
    write('\n'+'\n'.join('Dense data row %02d'%i for i in range(24)))
    call('MenuProgressVBlank')
    call('nrioUiScan')
    assert len(renders)==1 and renders.pop()[0]==dest
print('PASS both linked themed report surfaces, selection, no idle repaint, scrolling, scan and wait')
