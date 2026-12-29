"""Build a Windows lab ZIP from verified SD outputs, never from a cart directory."""
import argparse
import hashlib
from pathlib import Path
import runpy
import subprocess
import tempfile
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED

p=argparse.ArgumentParser(description=__doc__)
for key in ('menu','emulator','winbuild','notices','output'):
    p.add_argument(key,type=Path)
a=p.parse_args()
ncard=a.emulator/'tools/ncard'
pack=runpy.run_path(str(Path(__file__).with_name('package-xulu.py')))
with tempfile.TemporaryDirectory() as d:
    sd=Path(d)/'SD.zip'
    pack['package'](a.menu,sd)
    with ZipFile(sd) as z:
        items={'xulumenu.dsi':z.read('SD/xulumenu.dsi'),
               'nrioTool.nds':z.read('SD/nrioTool.nds'),
               'XuluDisk.nds':z.read('SD/nrioFiles/XuluDisk.nds')}
        for name in z.namelist():
            if name.startswith('SD/nrioFiles/docs/'):
                items['docs/'+Path(name).name]=z.read(name)
items['xmenu.dat']=(a.menu/'xmenu.dat').read_bytes()
items['xov.py']=(a.menu/'tools/xov.py').read_bytes()
items['LICENSE']=(a.emulator/'LICENSE').read_bytes()
items['libfat-notices.txt']=a.notices.read_bytes()
for name in ('NCard.exe','EeviProbe.exe','MakeCart.exe','InstallLab.exe','FaultLab.exe','RetailSave.exe','MapCheck.exe','BootLab.nds'):
    data=(a.winbuild/name).read_bytes()
    if not data or (name.endswith('.exe') and not data.startswith(b'MZ')):
        raise ValueError(name)
    items[name]=data
if items['BootLab.nds']!=(ncard/'boot/BootLab.nds').read_bytes():
    raise ValueError('BootLab mismatch')
for stem in ('Run-EeviCart','Export-Dumps','Direct-XuluDisk','Trace-Boot','Test-USB','Run-DSi','Run-1GiB','Run-2GiB','Run-NCard'):
    name=stem+'.cmd'
    data=(ncard/name).read_text().replace('\n','\r\n').encode()
    if (a.winbuild/name).read_bytes()!=data:
        raise ValueError('Rebuild stale '+name)
    items[name]=data
for name in ('EEVICART.md','boot/README.md','banks/README.md','LAB21.md','map-report.py','LAB20.md','trace-review.py','LAB19.md','diagnose.py','WINDOWS.md','DSI.md','LAB12.md','LAB13.md','LAB15.md','LAB16.md','LAB18.md',
             'TIMING.md','import-cart.py','boot/captures.py','benchmark/README.md',
             'benchmark/measure-switch.py'):
    items[name]=(ncard/name).read_bytes()
syms=subprocess.check_output(['python3',ncard/'benchmark/measure-switch.py','--elf',
                              a.menu/'data/dual.elf'],text=True).strip()
items['Benchmark.cmd']=f'''@echo off
setlocal
cd /d "%~dp0"
if not exist cart\\ready.txt goto stop
if exist timing.log goto stop
set "MELONDS_NCARD_BENCH={syms}"
NCard.exe cart xmenu.dat 2>timing.log
exit /b %errorlevel%
:stop
echo Set up a virtual cart first. Move any old timing.log before recording.
pause
exit /b 1
'''.replace('\n','\r\n').encode()
items['README.md'] = b"""# N-Card Windows lab

Start with [Windows setup](WINDOWS.md). Use a new folder for each virtual cart.
Keep your original saves and NAND dumps separate.

- [DSi mode](DSI.md)
- [Virtual NAND saves](LAB20.md)
- [Overlay verification and timing](LAB21.md)
- [Boot tests](boot/README.md) and [save banks](banks/README.md)

The source-based tests require the [development fork](https://github.com/nextcode4u/Melon-DS-N-card-DEV-EMU/tree/N-Card/tools/ncard).
"""
pack['verify_links'](items)
items['SHA256SUMS']=''.join(f'{hashlib.sha256(data).hexdigest()}  {name}\n'
                            for name,data in sorted(items.items())).encode()
with ZipFile(a.output,'x') as z:
    for name,data in sorted(items.items()):
        z.writestr(ZipInfo(name),data,compress_type=ZIP_DEFLATED)
with ZipFile(a.output) as z:
    assert set(z.namelist())==set(items)
    for name,data in items.items():
        if z.read(name)!=data: raise ValueError('Bad archive member '+name)
print('PASS',len(items),'lab files, benchmark',syms)
