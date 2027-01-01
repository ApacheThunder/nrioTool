"""Replay the 8 Gbit FPGA DS-Linker from the owner's private block-0 backup."""
from pathlib import Path
from zipfile import ZipFile
from tempfile import TemporaryDirectory
from struct import unpack_from
import hashlib
import subprocess
import sys
import zlib

archive, runner, replacement = [Path(n).resolve(strict=True) for n in sys.argv[1:]]
if not __debug__:
    raise RuntimeError("Enable assertions")
with ZipFile(archive) as z:
    def one(name, length):
        [entry] = [i for i in z.infolist() if Path(i.filename).name.lower() == name]
        assert entry.file_size == length
        return z.read(entry)
    info = one('backup.info', 1048)
    main = one('main.bin', 262144)
    spare = one('spare.bin', 8192)
assert unpack_from('<8s4I',info)==(b'NRIOB01\0',0x2514d3ec,128,
                                   zlib.crc32(main)^0xffffffff,zlib.crc32(spare)^0xffffffff)
assert hashlib.sha256(replacement.read_bytes()).hexdigest()=='fa0034797cab3da4100528b91f1923c3ec5883f0164e9e7bde26a3de8fdbcb58'
with TemporaryDirectory() as tmp:
    records = b''.join(main[i*2048:i*2048+2048]+spare[i*64:i*64+64] for i in range(128))
    (Path(tmp)/'capture').write_bytes(records+info[24:])
    subprocess.run([runner,'--fpga','capture',replacement],cwd=tmp,check=True)
