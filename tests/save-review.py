"""Exercise SD-only comparisons and explicit recovery. Optional arguments: six hardware captures."""
import binascii
from pathlib import Path
import os
import shutil
import struct
import subprocess
import sys
import tempfile

root=Path(__file__).resolve().parents[1]
src=root/'arm9/source'
native=root/'XuluMenu/arm9/source/native'
captures=[Path(s).resolve() for s in sys.argv[1:]]
assert len(captures) in (0,6)
half=0x40000
blank=bytes([255])*half

def block(size,kind,seq,time=0,trainer=1):
    data=bytearray(size)
    data[0x74]=trainer
    data[0x89]=time
    struct.pack_into('<IIIIHH',data,size-20,1,seq,size,0x20060623,kind,
                     binascii.crc_hqx(data[:-20],0xffff))
    return bytes(data)

def part(seq,time,trainer=1):
    return block(0xc100,0,seq,time,trainer).ljust(half,b'\xff')

with tempfile.TemporaryDirectory() as t:
    os.chdir(t)
    subprocess.run(['cc','-std=gnu11','-O1','-Wall','-Wextra','-Werror',
        '-fsanitize=address,undefined','-no-pie','-ffunction-sections','-Wl,--gc-sections',
        '-I',src,root/'tests/save-review.c',src/'diagnostics/save-review.c',
        src/'diagnostics/save-snapshot.c',native/'save-record.c','-o','review'],check=True)
    sd=Path('sd:')
    folder=sd/'DIA99'
    folder.mkdir(parents=True)
    def compare(folder,state,action='0'):
        before={p:p.read_bytes() for p in sd.rglob('*') if p.is_file()}
        subprocess.run(['./review',folder,str(state),action],check=True)
        assert all(p.read_bytes()==v for p,v in before.items())
        if action!='confirm':
            assert set(before)=={p for p in sd.rglob('*') if p.is_file()}
    def pair(name,data):
        for i in (0,1):
            (folder/f'{name}{i}.BIN').write_bytes(data)
    old=(block(0xc100,0,1,10)+block(0x121e0,1,1)).ljust(half,b'\xff')
    new=part(2,20)
    (folder/'SYSTEM.SDB').write_bytes((bytes(12)+b'ADAE').ljust(half,b'\0'))
    (folder/'SAVE00.BIN').write_bytes(blank+old)
    pair('LOW',blank)
    pair('HIGH',old)
    pair('SRAM',old)
    compare(folder,1)
    pair('SRAM',part(2,20,2))
    compare(folder,3)
    pair('SRAM',part(2,8))
    compare(folder,4)
    pair('SRAM',part(1,20))
    compare(folder,4)
    pair('SRAM',part(3,25))
    compare(folder,2) # counter gap
    pair('SRAM',new)
    (folder/'SRAM1.BIN').write_bytes(blank)
    compare(folder,5)
    pair('SRAM',new)
    (folder/'LASTSAVE.SDB').write_bytes(b'bad')
    compare(folder,2)
    (folder/'LASTSAVE.SDB').unlink()
    (folder/'EXPORT.SAV').write_bytes(blank+old)
    compare(folder,4)
    (folder/'EXPORT.SAV').unlink()
    (sd/'REC000').mkdir()
    (sd/'REC000/COPY.SAV').write_bytes(b'keep')
    compare(folder,2,'confirm')
    assert (sd/'REC001/COPY.SAV').read_bytes()==new+old
    for i,cap in enumerate(captures):
        dest=sd/cap.name
        shutil.copytree(cap,dest)
        if i<3:
            compare(dest,2,'confirm')
            assert (sd/f'REC{i+2:03}/COPY.SAV').read_bytes()==(cap/'SRAM0.BIN').read_bytes()+(cap/'HIGH0.BIN').read_bytes()
        elif i<5:
            compare(dest,1)
        else:
            compare(dest,2,'1')
    print("PASS SD review, read stability, trainer, counters, explicit copy and preservation")
