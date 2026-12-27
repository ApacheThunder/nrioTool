"""Read reports from ONE N-Card. Never treat cached tags as physical scan results."""
import argparse
import re
import struct
from collections import Counter, defaultdict
from pathlib import Path

CHUNK = 16384
MAX_CHUNKS = (512 << 20) // CHUNK
MASK = 0xffffffff
FACTOR = 2654435761
SPLIT = (MASK * FACTOR) & MASK
FLAGS = {"ECC-mismatch", "read-failure", "read-retried", "bitmap-listed", "unusual-spare"}


def fingerprint(data):
    value = 2166136261
    for byte in data:
        value = ((value ^ byte) * 16777619) & MASK
    return value


def health(text):
    """Count each physical location and symptom at most once per completed scan."""
    counts = Counter()
    observed = set()
    geometry = None
    complete = skipped = 0
    for section in re.split(r'(?m)^NAND ', text)[1:]:
        h = re.match(r'([0-9A-Fa-f]{8})\. (64|128) pages/block\.', section)
        end = re.search(r'(?m)^Scan complete: (\d+)/(\d+) blocks, bitmap status [012] at [0-9A-Fa-f]{8}\.', section)
        if not h or not end or end[1] != end[2]:
            skipped += 1
            continue
        g = (h[1].upper(), int(h[2])*2048, int(end[2]))
        if not 0 < g[2]*g[1] <= 2**31 or (geometry and geometry != g):
            raise ValueError("invalid or mixed NAND geometries")
        geometry = g
        complete += 1
        observed.clear()
        for row in section.splitlines():
            match = re.fullmatch(r'(?:Recheck )?([0-9a-fA-F]{8})(?: (?:data|boot|metadata|reserved))?:(.*)', row)
            if not match:
                continue
            addr = int(match[1],16)
            if addr % g[1] or addr >= g[2]*g[1]:
                raise ValueError("invalid physical block offset")
            observed.update((addr, flag) for flag in FLAGS.intersection(match[2].split()))
        counts.update(observed)
    if geometry is None:
        raise ValueError("no complete NAND scan")
    return geometry, complete, skipped, counts


def pair(text):
    """Only associate logical events with a completed title and reference CRC."""
    result = set()
    title = None
    for line in text.splitlines():
        if line.upper().endswith('.NDS'):
            title, pending = line.upper(), set()
        elif title:
            ecc = re.fullmatch(r'chunk (\d+) sector (\d+) ECC (\d+)',line)
            loc = re.fullmatch(r'chunk (\d+) offset ([0-9A-Fa-f]{8}) split ([01]) rawdiff ([01]) unresolved ([01])',line)
            end = re.fullmatch(r'SD ([0-9A-Fa-f]{8}) raw [0-9A-Fa-f]{8} checked ([0-9A-Fa-f]{8})',line)
            if ecc:
                i, sector, status = map(int,ecc.groups())
                if sector >= 32 or i >= MAX_CHUNKS or status not in range(1,5):
                    raise ValueError("invalid ECC event")
                pending.add((i,sector,('','data-corrected','ECC-bit','uncorrectable','no-vote')[status]))
            elif loc:
                i = int(loc[1])
                if i >= MAX_CHUNKS or i*CHUNK != int(loc[2],16):
                    raise ValueError("invalid chunk offset")
                if loc[3]=='1':
                    pending.add((i,-1,'split'))
                if loc[5]=='1':
                    pending.add((i,-1,'unresolved'))
            elif end:
                ref = end[1].upper()
                if ref != end[2].upper():
                    pending.add((-1,-1,'checked-CRC-mismatch'))
                result.update((title,ref,*event) for event in pending)
                title = None
    if title:
        raise ValueError("incomplete game report")
    return result


def cache(data, pages, blocks):
    """Translate valid watched chunk tags by enumerating aligned physical locations."""
    if len(data)<48:
        raise ValueError("short cache")
    key=struct.unpack_from('<12I',data)
    n=key[5]
    if (key[0]!=0x34433742 or not 0<n<=MAX_CHUNKS or len(data)!=48+4*n
            or (key[2]+CHUNK-1)//CHUNK!=n or
            fingerprint(data[:44])^fingerprint(data[48:])!=key[11]):
        raise ValueError("cache format or checksum")
    step=pages*2048
    if pages not in (64,128) or not 0<blocks*step<=2**31:
        raise ValueError("invalid geometry")
    base=0x1000000 if pages==128 else 0x800000
    tags={((a*FACTOR)&MASK):a for a in range(base,step*blocks,CHUNK)}
    rows=[]
    for i,(tag,) in enumerate(struct.iter_unpack('<I',data[48:])):
        if tag==1:
            rows.append((i,'unverified',None))
        elif tag==SPLIT:
            rows.append((i,'split',None))
        elif tag & 1:
            addr=tags.get(tag & ~1)
            rows.append((i,'watch' if addr is not None else 'unknown',addr))
    return key[1],rows


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('health',type=Path)
    parser.add_argument('reports',nargs='*',type=Path)
    parser.add_argument('--watch', type=Path, help='create a new watch file from the supplied cache hints')
    args=parser.parse_args()
    targets=set()
    try:
        (chip,step,blocks),n,skipped,counts=health(args.health.read_text())
        print(f'{chip} | {blocks} blocks of {step//1024} KiB | complete {n}, skipped {skipped}')
        for (addr,flag),hits in sorted(counts.items()):
            print(f'physical {addr:08X} {flag} {hits}/{n}')
        print('Repeated physical flags',sum(v>=2 for v in counts.values()))
        titles=Counter()
        seen=set()
        for path in args.reports:
            data=path.read_bytes()
            if data in seen:
                print('Duplicate ignored',path.name)
                continue
            seen.add(data)
            if path.suffix.upper()=='.B74':
                header,rows=cache(data,step//2048,blocks)
                if path.stem.upper()!=f'{header:08X}':
                    raise ValueError(f'cache filename mismatch {path.name}')
                for i,kind,addr in rows:
                    if addr is not None:
                        targets.add(addr//step*step)
                    loc='' if addr is None else f' candidate block {addr//step*step:08X}'
                    print(f'cache {header:08X} chunk {i} {kind}{loc}')
            else:
                titles.update(pair(data.decode()))
        for (title,ref,i,sector,kind),hits in sorted(titles.items()):
            where='' if i<0 else f' chunk {i}'
            if sector>=0:
                where+=f' sector {sector}'
            print(f'logical {title} {ref}{where} {kind} in {hits} distinct reports')
        if args.watch:
            if not 1<=len(targets)<=32:
                raise ValueError('supply caches with between 1 and 32 candidate blocks')
            with args.watch.open('x',encoding='ascii') as output:
                for word in (int(chip,16),step//2048,blocks,len(targets),*sorted(targets)):
                    print(f'{word:08X}',file=output)
            print(f'Watch list created for {len(targets)} blocks')
    except (ValueError,OSError) as exc:
        parser.error(str(exc))


if __name__=='__main__':
    main()
