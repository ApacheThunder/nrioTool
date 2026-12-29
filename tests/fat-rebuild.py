"""Run the PC reconstructor on synthetic FAT16 forks and verify its output."""
from pathlib import Path
import struct
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]


def make_image():
    image = bytearray(8192 * 512)
    struct.pack_into('<HBHBHHBH', image, 11, 512, 1, 1, 2, 16, 8192, 248, 32)
    image[510:512] = b'\x55\xaa'
    image[66*512:67*512] = bytes(range(256))*2
    image[67*512:68*512] = b'A'*512
    image[68*512:69*512] = b'B'*512
    image[69*512:70*512] = b'C'*512
    for i in range(2):
        struct.pack_into('<6H', image, (1+32*i)*512, 65528, 65535, 3, 65535, 65535, 65535)
    entry = 65*512
    image[entry:entry+11] = b'SAVE    SAV'
    struct.pack_into('<HI', image, entry+26, 2, 900)
    return image


def link(img, copy, c, value):
    struct.pack_into('<H', img, (1+32*copy)*512+2*c, value)


def run(img, name, expected):
    src = tmp/'original.img'
    src.write_bytes(img)
    out = tmp/name
    cmd = [tmp/'fat-rebuild', src]
    preview = subprocess.run(cmd, capture_output=True)
    assert (preview.returncode == 0) == expected, name
    result = subprocess.run(cmd+[out], capture_output=True)
    assert (result.returncode == 0) == expected, (name, result.stderr)
    assert src.read_bytes() == img
    if not expected:
        assert not out.exists()
        return
    fixed = (out/'rebuilt.img').read_bytes()
    boot=img[:512]
    if name == "stock-label":
        boot[43:54] = b'NO NAME    '
    assert fixed[:512] == boot and fixed[65*512:] == img[65*512:]
    assert fixed[512:33*512] == fixed[33*512:65*512]
    assert struct.unpack_from('<HH', fixed, 512+4) == (3, 65535)
    assert (out/'cluster-5.chk').read_bytes() == b'C'*512
    assert subprocess.run(cmd+[out], capture_output=True).returncode != 0
    assert (out/'rebuilt.img').read_bytes() == fixed


with tempfile.TemporaryDirectory() as td:
    tmp = Path(td)
    subprocess.run([root/'tools/build-fat-rebuild.sh'], cwd=tmp, check=True)
    for side in range(2):
        test = make_image()
        link(test, side, 2, 65535)
        link(test, 1-side, 3, 0)
        run(test, f'truncated-{side}', True)
        link(test, side, 2, 4)
        run(test, f'ambiguous-{side}', False)
        link(test, side, 4, 5)
        link(test, 1-side, 4, 5)
        run(test, f'wrong-length-{side}', True)
        link(test, 0, 4, 65535)
        link(test, 1, 4, 65535)
        entry = 65*512+32
        test[entry:entry+11] = b'OTHER   SAV'
        struct.pack_into('<HI', test, entry+26, 4, 512)
        run(test, f'owned-{side}', True)
        struct.pack_into('<HI', test, entry+26, 2, 512)
        run(test, f'crosslink-{side}', False)
    test = make_image()
    link(test, 0, 2, 65535)
    link(test, 1, 2, 2)
    run(test, 'loop', False)
    run(test[:-512], 'short', False)
    test = make_image()
    link(test, 1, 2, 65535)
    link(test, 1, 3, 65527)
    run(test, 'bad', False)
    test = make_image()
    link(test, 1, 2, 65535)
    test[38] = 0x29
    test[43:54] = b'FLASHFORMAT'
    run(test, 'stock-label', True)
    test[65*512+32:65*512+44] = b'FLASHFORMAT\x08'
    run(test, 'root-label', True)
    print('PASS reversed mirrors, exact length, missing links, competing heads, ambiguous forks, '
          'loops, bad blocks, truncated input, fragments and overwrite protection')
