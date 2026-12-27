"""Offline checks for links in the release archives."""
from pathlib import Path
import runpy

verify = runpy.run_path(str(Path(__file__).resolve().parents[1] / 'tools/package-xulu.py'))['verify_links']
files = {
    'docs/start.md': b'[external](https://example.org) [local](#anchor) [other](../README.md#help)',
    'README.md': b'[Getting started](docs/start.md)',
}
verify(files)
for name in ('readme.md', 'other.md', '../README.md'):
    broken = dict(files)
    broken['docs/start.md'] = f'[missing](../{name}#help)'.encode()
    try:
        verify(broken)
    except ValueError as exc:
        assert 'docs/start.md' in str(exc)
    else:
        raise AssertionError(name)
print('PASS local archive links, external URLs, anchors and missing or mis-cased files')
