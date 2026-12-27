from pathlib import Path
import struct,sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from nand_history import health,cache,pair,fingerprint,FACTOR,MASK,SPLIT

scan="""NAND 2555D5EC. 128 pages/block. Read-only quick scan.
01FC0000 data: ECC-mismatch
Scan complete: 8192/8192 blocks, bitmap status 0 at 00000000.
Recheck 01FC0000: ECC-mismatch
"""
g,n,skip,c=health(scan*2+scan.replace('complete','stopped'))
assert n==2 and skip==1 and c[(0x01fc0000,'ECC-mismatch')]==2
def invalid(f,*args):
    try:f(*args)
    except ValueError:return
    raise AssertionError('malformed report accepted')
invalid(health,scan+scan.replace('128 pages','64 pages'))
invalid(health,scan.replace('01FC0000','01FC0001'))
key=struct.pack('<11I',0x34433742,0,49152,0,0,3,0,0,0,0,0)
tags=struct.pack('<III',1,SPLIT,(0x01fe8000*FACTOR&MASK)|1)
data=key+struct.pack('<I',fingerprint(key)^fingerprint(tags))+tags
assert cache(data,128,8192)[1]==[(0,'unverified',None),(1,'split',None),(2,'watch',0x01fe8000)]
invalid(cache,data[:-1],128,8192)
invalid(cache,data[:-1]+bytes([data[-1]^1]),128,8192)
invalid(pair,'test.nds\nchunk 1 sector 2 ECC 1\n')
print('PASS count once per complete scan, geometry, split, cache integrity and unverified tags')
if len(sys.argv)>1:
    root=Path(sys.argv[1])
    reports={f.read_text() for f in root.glob('PAIR*.TXT')}
    assert len(reports)==2
    same=set.intersection(*(pair(s) for s in reports))
    assert sum(e[-1]=='data-corrected' for e in same)==4
    assert sum(e[-1]=='split' for e in same)==1
    assert (138,'watch',0x01fe8000) in cache((root/'296CE447.B74').read_bytes(),128,8192)[1]
    print('PASS two distinct hardware reports, four corrections and one separate split')

tags=struct.pack('<32768I',*([0]*32767+[1]))
key=struct.pack('<11I',0x34433742,0,512<<20,2,0,32768,0,0,0,0,0)
data=key+struct.pack('<I',fingerprint(key)^fingerprint(tags))+tags
assert cache(data,128,8192)[1]==[(32767,'unverified',None)]
invalid(cache,data[:-4],128,8192)
print('PASS final high chunk and truncated large cache')
