#!/usr/bin/env python3
"""Read-only audit of Xulu-Pair-Check folders or one 512 KiB save.
Checks are diagnostic. Never selects a recovery candidate or rewrites data.
"""
import argparse
from binascii import crc_hqx, crc32
from hashlib import sha256
from pathlib import Path
import re
import struct

HALF = 0x40000
SIZE = 2*HALF
CITY = (("profile",8,0x3480),("freeplay1",0x3480,0x37df4),
        ("freeplay2",0x37df4,0x6c768))

def city(data):
    if len(data)!=SIZE or data[:8]!=b"SimCity\0":
        return {"format":"wrong size or missing YC2P signature"}
    result={}
    for bit,(name,start,end) in enumerate(CITY):
        active = bit==0 or data[16] & (1<<bit)
        if not active:
            result[name]="inactive"
            continue
        stored=int.from_bytes(data[start:start+8],"little")
        actual=sum(data[start+8:end])
        result[name]="match" if stored==actual else f"mismatch stored {stored:X} computed {actual:X}"
    return result

def diamond(data):
    """Check core blocks independently. Do not infer the active partition."""
    if len(data)!=SIZE:
        return {"format":"wrong size"}
    result={}
    for base in (0,HALF):
        for i,(name,a,b) in enumerate([("general",0,0xc100),("storage",0xc100,0x1e2e0)]):
            block=data[base+a:base+b]
            key=f"{base:05X} {name}"
            if block==bytes([255])*len(block):
                result[key]="blank"
                continue
            _,_,size,magic,kind,crc=struct.unpack_from("<IIIIHH",block,len(block)-20)
            if size!=len(block) or magic!=0x20060623 or kind!=i:
                result[key]="unrecognized footer"
            else:
                result[key]="match" if crc_hqx(block[:-20],0xffff)==crc else "CRC mismatch"
    return result

def owner(record):
    if len(record)<12: return None
    lengths=struct.unpack("<3H",record[:6])
    crcs=struct.unpack("<3H",record[6:12])
    if len(set(lengths))!=1 or len(set(crcs))!=1:return None
    n=lengths[0]
    s=record[12:12+n]
    if not 6<=n<=256 or len(s)!=n or record[12:12+3*n]!=s*3:return None
    if s[:1]!=b'\\' or s[-1:]!=b'\0' or b'\0' in s[:-1]:return None
    crc=65535
    for ch in s:
        crc^=ch
        for _ in range(8):crc=(crc>>1)^(0xa001 if crc&1 else 0)
    if crc!=crcs[0]:return None
    return s[1:-1].decode('ascii','replace').split('/')[-1].upper()

def inspect(name,data,kind):
    print(name,len(data),sha256(data).hexdigest())
    if len(data)==SIZE and data in (bytes(SIZE),b'\xff'*SIZE):
        print('  uniform data')
        return
    for k,v in (diamond(data) if kind=='diamond' else city(data)).items():
        print(' ',k,v)

def audit(folder):
    report=(folder/'REPORT.TXT').read_text(errors='replace')
    files={}
    for name in ['DISK.BIN','OLDER.BIN','DIAMOND.BIN','DOLD.BIN','LOW.BIN',
                 'HIGH.BIN','SRAM.BIN','SYSTEM.BIN','JOURNAL.BIN']:
        p=folder/name
        if not p.is_file():continue
        if p.stat().st_size>SIZE:
            print(name,'oversize, skipped')
            continue
        data=p.read_bytes()
        line=rf'^{re.escape(name)} {len(data)} nonFF \d+ CRC {crc32(data):08X} verified$'
        if not re.search(line, report, re.M):
            print(name,'capture CRC or report unconfirmed, excluded')
            continue
        files[name]=data
        if name in ('DISK.BIN','OLDER.BIN'): inspect(name,data,'city')
        if name in ('DIAMOND.BIN','DOLD.BIN'): inspect(name,data,'diamond')
    for line in report.splitlines():
        if line.startswith(('chunk ','SD ','Selector ','City selector ','ADAE selector ')):
            print(line)
    game=owner(files.get('JOURNAL.BIN',b''))
    print('Strict pending owner',repr(game))
    if game not in ('BADAE.SAV','BYC2P.SAV'):return
    overlay=files.get('SYSTEM.BIN',b'')
    if len(overlay)!=HALF or overlay[12:16]!=game[1:5].encode() or 'worker 1' not in report:
        print('Overlay/owner unconfirmed. No live comparison.')
        return
    parts=[]
    for i,name in enumerate(['LOW.BIN','HIGH.BIN']):
        state=re.search(rf'^bank {i+1} state ([12])$',report,re.M)
        if not state or len(files.get(name,b''))!=HALF:
            print('Incomplete bank evidence'); return
        if state[1]=='1':
            if parts==[None] or files[name]!=b'\xff'*HALF:
                print('Ambiguous erased state');return
            parts.append(None)
        else:parts.append(files[name])
    if None in parts:
        ram=files.get('SRAM.BIN',b'')
        if len(ram)!=HALF or 'SRAM stable 1' not in report or ram in (bytes(HALF),b'\xff'*HALF):
            print('Active SRAM unconfirmed');return
        parts[parts.index(None)]=ram
    live=b''.join(parts)
    inspect('Candidate live image (RAM only)',live,'diamond' if game=='BADAE.SAV' else 'city')
    disk=files.get('DIAMOND.BIN' if game=='BADAE.SAV' else 'DISK.BIN',b'')
    if len(disk)==SIZE:
        diff=[i for i,(a,b) in enumerate(zip(disk,live)) if a!=b]
        print('Disk versus live differences',len(diff),'first offsets',[hex(i) for i in diff[:8]])

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('path',type=Path)
    p.add_argument('--game',choices=['city','diamond'],default='city')
    args=p.parse_args()
    if args.path.is_dir():audit(args.path)
    else:inspect(args.path.name,args.path.read_bytes(),args.game)
