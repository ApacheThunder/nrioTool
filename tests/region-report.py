"""Check the offline report against incomplete writes and interrupted manager runs."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from region_report import compare_udisk, progress, report
import struct

start = 'Checking and writing uDisk payload 0x00080000.\n'
end = 'uDisk payload 0x00080000 verified.\n'
success = 'All rewritten blocks verified.\n'
blocks = [0x80000]
assert 'passed' in progress(start+end+success, blocks)[1]
assert 'not confirmed' in progress(start+end+success[:-1], blocks)[1]
assert 'not confirmed' in progress(start+end+'Final verification failed.\n', blocks)[1]
assert 'cancellation' in progress('Cancelled before write.\n', blocks)[1]
assert 'unknown' in progress(start[:-1], blocks)[1]
for bad in (end, start+start, start+success, start+end+success+success,
            start+end+'Final verification failed.\n'+success,
            start+'Cancelled before write.\n', start.replace('80000','40000'),
            start+end.replace('80000','40000')):
    try:
        progress(bad, blocks)
    except ValueError:
        continue
    raise AssertionError(bad)
print('PASS truncated sessions, cancellation and inconsistent block history')

if len(sys.argv) > 1:
    cases = 0
    for line in Path(sys.argv[1]).read_text().splitlines():
        if not line.startswith('CUT '):
            continue
        _, path, verified, total = line.split()
        result = report(Path(path))
        assert f'Blocks logged as verified   {verified}/{total}' in result, result
        assert 'passed' not in result
        assert ('Final verification not confirmed' if verified == total else
                'No verification recorded for block') in result
        cases += 1
    assert cases == 39, cases
    print('PASS offline reports for', cases, 'simulated interruptions')

# Construct the stock map in memory, including unused allocation slots and footer.

def expect_invalid(blocks, image):
    try:
        compare_udisk(blocks, image)
    except ValueError:
        return
    raise AssertionError('Accepted inconsistent recovery evidence')

table = bytearray(b'\xff' * 0x20000)
for i in range(48):
    struct.pack_into('<I', table, 4*i, 0x80000+i*0x4000)
table[-8:] = bytes.fromhex('0300000067616f00')
image = b'\x1e'*661568
payload = image.ljust(0xc0000,b'\xff')
for size in (0x20000,0x40000):
    blocks = {0x80000+i:payload[i:i+size] for i in range(0,len(payload),size)}
    expect_invalid(blocks,image)
    assert 'No map evidence' in compare_udisk(blocks,image,payload_only=True)[0]
    blocks[0x40000] = bytes(table).ljust(size,b'\xff')
    try:
        compare_udisk(blocks,image,payload_only=True)
    except ValueError:
        pass
    else:
        raise AssertionError('Payload mode ignored an extra block')
    expect_invalid(blocks,image)  # A matching prefix alone is insufficient.
    for i in range(48,0x10000//4):
        struct.pack_into('<I',table,4*i,(0xffffffff+(i%8)*0x4000)&0xffffffff)
    blocks[0x40000] = bytes(table).ljust(size,b'\xff')
    assert 'Previous firmware matched' in compare_udisk(blocks,image)[1]
    expect_invalid(blocks,image[:-1])
    expect_invalid(blocks,image+b'x')
    expect_invalid({a:b for a,b in blocks.items() if a!=0x80000},image)
    for address,offset in ((0x40000,0), (0x40000,0x1ffff), (0x80000,0), (0x140000-size,size-1)):
        changed=bytearray(blocks[address])
        changed[offset]^=1
        expect_invalid({**blocks,address:bytes(changed)},image)
    table[48*4:0x10000]=b'\xff'*(0x10000-48*4)
print('PASS 64/128-page maps, missing blocks, damaged firmware, padding and wrong release')
