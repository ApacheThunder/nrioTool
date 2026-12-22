"""Build empty FAT seeds and redirect only the test copies of production paths."""
from pathlib import Path
from struct import unpack_from
from subprocess import run
import sys
import zipfile

out = Path(sys.argv[1])
for header in ('xulu-config.h', 'xulu-file-install.h', 'xulu-file-restore.h'):
    text = (Path('arm9/source') / header).read_text()
    for prefix, alias in [('cart:/', 'test:/'), ('nitro:/', 'test:/nitro/'), ('sd:/', 'test:/media/')]:
        text = text.replace(prefix, alias)
        assert prefix not in text
    (out / header).write_text(text)

def array(data):
    return '{' + ','.join(map(str, data)) + '}'

with (out / 'fixtures.h').open('w') as f:
    volumes = []
    for bits, mib, spc in [(12, 120, 64), (16, 512, 32), (32, 2048, 32)]:
        image = out / 'disk.img'
        with image.open('wb') as disk:
            disk.truncate(mib << 20)
        run(['mkfs.fat', '--invariant', '-F', str(bits), '-s', str(spc), image], check=True)
        run(['fsck.fat','-n', image], check=True)
        with image.open('rb') as disk:
            boot = disk.read(512)
            reserved, fats, entries = unpack_from('<HBH', boot, 14)
            length = unpack_from('<H', boot, 22)[0] or unpack_from('<I', boot, 36)[0]
            sectors = unpack_from('<H', boot, 19)[0] or unpack_from('<I', boot, 32)[0]
            clusters = (sectors - reserved - fats*length - (entries+15)//16)//spc
            assert bits == (12 if clusters < 4085 else 16 if clusters < 65525 else 32)
            assert boot[11:14] == bytes([0,2,spc]) and sectors <= mib*2048
            print(f'static const Seed fat{bits}[] = {{',file=f)
            disk.seek(0)
            for i in range(reserved + fats*length + (entries+15)//16 + spc):
                data = disk.read(512)
                if any(data):
                    print(f'{{{i},{array(data)}}},',file=f)
            print('};',file=f)
            volumes.append(f'{{"FAT{bits} {mib} MiB",{sectors},fat{bits},sizeof fat{bits}/sizeof(Seed)}}')
        image.unlink()
    print('static const Volume volumes[] = {' + ','.join(volumes) + '};',file=f)
    # Only the three resource ranges checked by filemenu::stock are needed.
    stock = zipfile.ZipFile('assets/starter.zip').read('xmenu.dat')
    print('static void seedStock(unsigned char *dest) {',file=f)
    for offset, size in [(0x4559c,0x314),(0x88e50,0x1f4),(0x891d8,0x1960)]:
        print(f'{{ static const unsigned char data[]={array(stock[offset:offset+size])};'
              f' memcpy(dest+{offset},data,sizeof data); }}',file=f)
    print('}',file=f)
