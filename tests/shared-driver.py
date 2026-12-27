"""Compare all common files and reject stale copies or redirected includes."""
from pathlib import Path
import runpy
from tempfile import TemporaryDirectory

root=Path(__file__).resolve().parents[1]
verify=runpy.run_path(str(root/'tools/package-xulu.py'))['verify_driver']
assert verify(root, root/'XuluMenu')==19
with TemporaryDirectory() as work:
    base=Path(work)
    (base/'tools').mkdir()
    (base/'vendor').mkdir()
    (base/'tools/shared-driver.txt').write_text('test.h\n')
    (base/'vendor/test.h').write_text('original')
    for data in ('stale','// Shared with vendor\n#include "wrong.h"\n',
                 '// Shared with vendor\n#include "vendor/test.h"\nint extra;'):
        (base/'test.h').write_text(data)
        try: verify(base,base/'vendor')
        except ValueError: pass
        else: raise AssertionError(data)
print('PASS shared driver manifest and drift checks')
