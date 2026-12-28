"""Exercise snapshot creation without hardware. Optional arguments are DIA00/01/02 folders."""
from pathlib import Path
import tempfile, subprocess, sys, struct, os, shutil, re

root = Path(__file__).resolve().parents[1]
native = root/'XuluMenu/arm9/source/native'
size = 262144
blank = b'\xff'*size
captures = [Path(arg).resolve() for arg in sys.argv[1:]]
assert len(captures) in (0,3)

def record():
    path = b'\\BANKTEST/BADAE.SAV\0'
    crc = 65535
    for x in path:
        crc ^= x
        for _ in range(8):
            crc = (crc >> 1) ^ (0xa001 if crc&1 else 0)
    return struct.pack('<6H', *([len(path)]*3+[crc]*3))+path*3

with tempfile.TemporaryDirectory() as temp:
    os.chdir(temp)
    subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-g','-O1',
                    '-fsanitize=address,undefined','-no-pie','-I',root/'arm9/source',
                    '-DXULU_BANK_ROOT="cart:/dsystem/"',root/'tests/snapshot-fixture.c',
                    root/'arm9/source/diagnostics/save-snapshot.c',root/'arm9/source/diagnostics/save-review.c',
                    native/'bank-patch.c',native/'save-record.c','-o','snap'],check=True)
    cart=Path('cart:')
    db=cart/'dsystem'
    with tempfile.TemporaryDirectory() as raw:
        dest = Path(raw)/'sd:'
        dest.mkdir()
        subprocess.run([Path.cwd()/'snap', 'raw'], cwd=raw, check=True)
        for i in range(3):
            folder = dest/f'SNAP{i:03}'
            assert (folder/'SRAM0.BIN').read_bytes() == blank
            assert not (folder/'EXPORT.SAV').exists()
            assert ('Incomplete %d' % (i == 2)) in (folder/'REPORT.TXT').read_text()
        assert (dest/'SNAP000/SRAM1.BIN').read_bytes() == blank
        assert (dest/'SNAP001/SRAM1.BIN').read_bytes() == blank[:-1]+bytes(1)
        assert not (dest/'SNAP002/SRAM1.BIN').exists()
        print('PASS raw SRAM without cart filesystem')
    db.mkdir(parents=True)
    sd=Path('sd:')
    sd.mkdir()
    sav=cart/'BANKTEST/BADAE.SAV'
    sav.parent.mkdir()
    bak=Path(str(sav)+'.xulu-4m-bak')
    journal=db/'lastsave.sdb'
    types=db/'savetype.sdb'
    overlay=db/'system.sdb'
    memories=['LOW0.BIN','LOW1.BIN','HIGH0.BIN','HIGH1.BIN','SRAM0.BIN','SRAM1.BIN']
    def tree(path):
        return {f:f.read_bytes() for f in path.rglob('*') if f.is_file()}
    def run(mask, export=False, warn=False):
        before=tree(cart)
        prev=tree(sd)
        name,ok,warnings,created=subprocess.check_output(['./snap',str(mask)],text=True).split()
        assert ok=='1' and bool(int(warnings))==warn and int(created)==export,(name,warnings,created)
        assert before==tree(cart) and all(p.read_bytes()==v for p,v in prev.items())
        out=Path(name)
        assert (out/'REPORT.TXT').exists() and not (out/'EXPORT.TMP').exists()
        assert (out/'EXPORT.SAV').exists()==export
        assert (out/'SAVE00.BIN').read_bytes()==sav.read_bytes()
        assert (out/'SAVE01.BIN').read_bytes()==bak.read_bytes()
        for f in memories:
            assert (out/f).read_bytes()==Path(f).read_bytes()
        if export:
            sram=Path('SRAM0.BIN').read_bytes()
            expected=sram+Path('HIGH0.BIN').read_bytes() if mask==1 else Path('LOW0.BIN').read_bytes()+sram
            if mask==0: expected=sav.read_bytes()
            assert (out/'EXPORT.SAV').read_bytes()==expected
        return out

    for f in memories: Path(f).write_bytes(blank if f.startswith('LOW') else b'a'*size)
    sav.write_bytes(blank+b'a'*size)
    bak.write_bytes(blank*2)
    types.write_bytes(struct.pack('<4I',0xfeefab01,0x400000,0xfeefab02,0x440000))
    run(0)
    journal.write_bytes(record())
    run(1,warn=True) # missing overlay
    journal.write_bytes(b'bad')
    run(1,warn=True)
    journal.unlink()
    Path('SRAM1.BIN').write_bytes(blank)
    run(1,warn=True)
    print('PASS missing journal, missing overlay, malformed journal, unstable reads, no overwrite')
    for i,case in enumerate(captures):
        for f in memories: shutil.copyfile(case/f,f)
        for name,dest in [('LASTSAVE.SDB',journal),('SYSTEM.SDB',overlay),('SAVETYPE.SDB',types),
                          ('SAVE00.BIN',sav),('SAVE01.BIN',bak)]:
            dest.unlink(missing_ok=True)
            if (case/name).exists(): shutil.copyfile(case/name,dest)
        states=re.findall(r'(?:LOW|HIGH)0.BIN status=(\d)',(case/'REPORT.TXT').read_text())
        assert len(states)==2
        mask=sum(1<<j for j,state in enumerate(states) if state=='1')
        run(mask,export=i==1)
        if i==1:
            run(0,warn=True) # newer SRAM, both banks populated
            for f in ['SRAM0.BIN','SRAM1.BIN']: Path(f).write_bytes(Path('HIGH0.BIN').read_bytes())
            run(0,export=True)
            saved=sav.read_bytes()
            sav.write_bytes(b'x'+saved[1:])
            run(0,warn=True)
            sav.write_bytes(saved)
            for f in ['SRAM0.BIN','SRAM1.BIN']: shutil.copyfile(case/f,f)
            for suffix in ['0.BIN','1.BIN']:
                lo,hi=Path('LOW'+suffix),Path('HIGH'+suffix)
                a,b=lo.read_bytes(),hi.read_bytes()
                lo.write_bytes(b)
                hi.write_bytes(a)
            run(2,export=True)
            data=bytearray(overlay.read_bytes())
            data[0x300]^=1
            overlay.write_bytes(data)
            run(2,warn=True)
        print('PASS',case.name)

    subprocess.run(['./snap', 'retention'], check=True)
