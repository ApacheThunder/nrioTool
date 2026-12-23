"""Run ARM9's cart-menu preflight against a synthetic FAT16 and NAND map.
Only file/device I/O is simulated. Stop before staging the uDisk runtime.
"""
import argparse
import struct
import subprocess
from pathlib import Path

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0,
    UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_SP)

START, STOP, TABLE, LOGICAL, WORK = 0x4600, 0x023ff000, 0x023d0000, 0x023d1000, 0x02380000
SIZE = 967680  # C8806839 from the hardware status report


def replay(symbols, image, shift, spc, boundary, fault='', cart=None):
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    cpu.mem_map(0x02000000, 0x1000000)
    cpu.mem_map(0x01000000, 0x8000)
    cpu.mem_map(0x04000000,0x10000)
    offset, _, base, size = struct.unpack_from('<4I', image, 0x20)
    cpu.mem_write(base, image[offset:offset+size])
    itcm = symbols['__itcm_start']
    cpu.mem_write(itcm, bytes(cpu.mem_read(symbols['__itcm_lma'], symbols['__itcm_end']-itcm)))
    start = symbols['__bss_start__']
    cpu.mem_write(start, bytes(symbols['__bss_end__']-start))

    def write(addr, value, n=4):
        cpu.mem_write(addr, value.to_bytes(n, 'little'))

    pages = 1 << shift
    zone, index = divmod(START // (4*pages), 62)
    for name in ('opened','mounted'):
        write(symbols[name], 1, 1)
    write(symbols['__dsimode'],1,1)
    write(0x04004008,0x8000)
    write(symbols['writable'], int(fault=='writable'), 1)
    write(symbols['guarded']+16, symbols['guarded_read'] | 1)
    write(symbols['nrio_current_zone'], zone, 2)
    for name, value in [('sectors_per_block_shift',shift),('pages_per_block',pages),
                        ('page_in_block_mask',pages-1),('pending_logical_block',index),
                        ('old_physical_block',index),('pending_physical_block',63),
                        ('pending_page_count',boundary)]:
        write(symbols['nrio_'+name], value, 1)
    for name, value in [('sector_capacity',0x100000),('nand_data_base',0x1000000),
                        ('logical_block_map',LOGICAL),('physical_block_table',TABLE)]:
        write(symbols['nrio_'+name], value)
    cpu.mem_write(LOGICAL, bytes(range(64)))
    cpu.mem_write(TABLE, struct.pack('<64I', *range(128,192)))
    write(STOP+32, 2)  # ENOENT for autorun probes
    boot = bytearray(512)
    boot[0]=0xeb
    boot[510:]=b'\x55\xaa'
    struct.pack_into('<HBHBH',boot,11,512,spc,32,1,512)
    struct.pack_into('<H',boot,22,192)
    struct.pack_into('<I',boot,32,0x100000)
    first = 2 + (START-256)//spc
    count = (SIZE + 512*spc - 1)//(512*spc)
    fat = bytearray(192*512)
    for cluster in range(first,first+count):
        entry = cluster+1 if cluster+1 < first+count else 0xffff
        struct.pack_into('<H', fat, cluster*2, entry)
    if fault=='chain':
        struct.pack_into('<H', fat, first*2, 0xffff)

    # Independent expected map, including padding through the final cluster.
    live = bytearray(2048)
    for i in range(count*spc//32):
        block, page = divmod(i*8,pages)
        physical = 63 if not block and page < boundary else index+block
        addr = 0x1000000 + ((128+physical)*pages+page)*2048
        struct.pack_into('<I',live,4*i,addr)
    if fault=='stale':
        live[0] ^= 1
    events=[]
    content=cart if cart is not None else bytes(512)
    cursor=0
    def hook(c,pc,sz,name):
        nonlocal cursor
        a,b,d = [c.reg_read(r) for r in (UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2)]
        result=1
        if name=='stat':
            path=bytes(c.mem_read(a,48)).split(b'\0')[0]
            if path==b'cart:/xmenu.dat':
                write(b+4,first)
                write(b+8,0x8000)
                write(b+24,len(content) if cart is not None else SIZE,8)
                result=0
            else:
                assert path.startswith(b'cart:/autorun') and cart is None
                result=0 if fault=='autorun' else 0xffffffff
        elif name=='fopen':
            assert bytes(c.mem_read(a,16))==b'cart:/xmenu.dat\0'
            assert bytes(c.mem_read(b,3))==b'rb\0'
            result=WORK+0x10000
            cursor=0
        elif name=='fread':
            assert b==1
            chunk=content[cursor:cursor+d]
            if fault=='short' and cursor: chunk=chunk[:-1]
            c.mem_write(a, chunk)
            cursor+=len(chunk)
            result=len(chunk)
        elif name=='fclose':
            result=0
        elif name=='fgetc':
            result=0xffffffff
        elif name=='__crc32_from_thumb':
            import zlib
            result=zlib.crc32(bytes(c.mem_read(b,d)),a)
        elif name=='nrio_file_matches':
            import zlib
            assert b==len(content) and d==zlib.crc32(content)
            result=int(fault!='changed')
        elif name=='nrio_asset_expand':
            result=0
        elif name=='__errno':
            result=STOP+32
        elif name=='calloc':
            assert a*b<=0x40000
            result=WORK
        elif name=='nrioTool_check_cart_filesystem':
            result=0
        elif name=='guarded_read':
            assert b==1 and (not a or 32<=a<224)
            pos=(a-32)*512
            c.mem_write(d,bytes(boot if not a else fat[pos:pos+512]))
        elif name=='nrio_recovery_read':
            assert a==0x200000//512 and b==4
            events.append('compare')
            c.mem_write(d,bytes(live))
        elif name=='nrio_asset_info':
            events.append('stage')
            c.emu_stop()
            return
        elif name in ('nrio_load_zone','guarded_write','nrioTool_mount_setup_cart'):
            raise AssertionError(name)
        c.reg_write(UC_ARM_REG_R0,result)
        c.reg_write(UC_ARM_REG_PC,c.reg_read(UC_ARM_REG_LR))
    for name in ('fopen','fread','fclose','fgetc','__crc32_from_thumb','nrio_file_matches',
                 'nrio_asset_expand','nrio_srl_open','nrio_recovery_shutdown','nrioTool_check_cart_filesystem',
                 'nrioTool_mount_report_cart','nrioTool_unmount_setup_cart','nrio_slot1_allowed',
                 'stat','__errno','calloc','free','guarded_read','nrio_recovery_read',
                 'nrio_asset_info','nrio_load_zone','guarded_write','nrioTool_mount_setup_cart'):
        if name not in symbols and args.legacy: continue
        addr=symbols[name]
        cpu.hook_add(UC_HOOK_CODE,hook,name,begin=addr,end=addr)
    cpu.reg_write(UC_ARM_REG_SP,STOP-64)
    cpu.reg_write(UC_ARM_REG_LR,STOP|1)
    cpu.reg_write(UC_ARM_REG_R0,STOP+128)
    cpu.reg_write(UC_ARM_REG_R1,STOP+132)
    cpu.emu_start(symbols['nrioTool_prepare_xmenu_via_udisk']|1,STOP,count=4000000)
    if cart is not None and not cpu.reg_read(UC_ARM_REG_R0):
        assert not events and cpu.reg_read(UC_ARM_REG_PC)==STOP
        assert cpu.mem_read(STOP+132,4)==struct.pack('<I',len(cart))
        assert cpu.mem_read(0x02600000,len(cart))==cart
        return 'direct'
    if events==['compare','stage']:
        return 'matched'
    assert cpu.reg_read(UC_ARM_REG_PC)==STOP,hex(cpu.reg_read(UC_ARM_REG_PC))
    return bytes(cpu.mem_read(cpu.reg_read(UC_ARM_REG_R0),128)).split(b'\0')[0].decode()


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--legacy',action='store_true')
    parser.add_argument('menus',nargs='*',type=Path)
    args=parser.parse_args()
    sym={f[2]:int(f[0],16) for line in subprocess.check_output(
        ['arm-none-eabi-nm','arm9/nrioTool.elf'],text=True).splitlines() if len(f:=line.split())==3}
    rom=Path('nrioTool.nds').read_bytes()
    if args.legacy:
        msg=replay(sym,rom,7,64,8)
        print(msg)
        assert msg=='No stable NAND address.\nFAT LBA 00004600, entry 0'
    else:
        for shift in (6,7):
            for spc in (32,64):
                for boundary in (0,8,1<<shift):
                    assert replay(sym,rom,shift,spc,boundary)=='matched'
                assert '00004604, entry 0' in replay(sym,rom,shift,spc,1)
                assert '00004624, entry 1' in replay(sym,rom,shift,spc,9)
                assert 'differs' in replay(sym,rom,shift,spc,8,'stale')
                assert 'chain' in replay(sym,rom,shift,spc,8,'chain')
                assert '00004600, entry 0' in replay(sym,rom,shift,spc,8,'writable')
        print('PASS linked 0x4600 FAT walk, pending pages, stale maps and write guards (32 cases)')

        assert 'autorun' in replay(sym,rom,7,64,1,'autorun')
        for path in [Path('XuluMenu/xmenu.dat')]+args.menus:
            cart=path.read_bytes()
            assert replay(sym,rom,7,64,1,'stale',cart)=='direct'
            assert 'reread' in replay(sym,rom,7,64,1,'changed',cart)
            assert 'read or layout' in replay(sym,rom,7,64,1,'short',cart)
            bad=cart[:-1]+bytes([cart[-1]^1])
            assert 'Unrecognized' in replay(sym,rom,7,64,1,'stale',bad)
            print('PASS direct cart file, stale map, changed reread, short and corrupt image',path)
