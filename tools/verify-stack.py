"""Verify the N-Card development checkouts together. No device or publication access."""
import argparse
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
VENDOR = ROOT / 'XuluMenu'
TOOLS = ROOT / 'tools'


def run(where, *cmd):
    subprocess.run(cmd, cwd=where, check=True)


def mirrors(menu, emulator, sync):
    shared = (TOOLS/'shared-menu.txt').read_text().splitlines()
    if not shared or len(shared) != len(set(shared)):
        raise ValueError('Invalid shared-menu.txt')
    pairs = [(menu / name, VENDOR / name, ROOT) for name in shared]
    if emulator:
        src = menu/'arm9/source/format'
        dst = emulator/'tools/ncard/format'
        pairs += [(src/name, dst/name, emulator) for name in
                  ('format-native.inc','format-native.h','nand_ecc.h','runtime.c','runtime.h','payload.c','updater.h')]
        pairs.append((src/'geometry.h',emulator/'src/NCardGeometry.h',emulator))
    changed = []
    for source, dest, repo in pairs:
        if not source.resolve().is_relative_to(menu) or not dest.resolve().is_relative_to(repo):
            raise ValueError('Unsafe mirror path')
        if source.is_symlink() or dest.is_symlink() or not dest.is_file():
            raise ValueError(f'Inspect missing or linked target {dest}')
        if source.read_bytes() == dest.read_bytes():
            continue
        rel = dest.relative_to(repo)
        if sync and subprocess.check_output(['git','status','--porcelain','--',rel],cwd=repo):
            raise ValueError(f'Keep local changes in {dest}. Resolve before syncing.')
        changed.append((source,dest))
    if changed and not sync:
        raise ValueError('Source drift:\n'+'\n'.join(str(dst) for _,dst in changed))
    for source,dest in changed:
        with tempfile.NamedTemporaryFile(dir=dest.parent,delete=False) as file:
            file.write(source.read_bytes())
            tmp = Path(file.name)
        tmp.chmod(dest.stat().st_mode & 0o777)
        tmp.replace(dest)
    print(f'Checked {len(pairs)} source pairs, updated {len(changed)}',flush=True)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('menu',type=Path)
    parser.add_argument('--emulator',type=Path)
    parser.add_argument('--sync',action='store_true',help='Refresh clean mirrored sources only')
    parser.add_argument('--build',action='store_true',help='Build local menus, disk and nrioTool before testing')
    parser.add_argument('--sources-only',action='store_true')
    parser.add_argument('--firmware',choices=['development','historical'],default='development')
    args=parser.parse_args()
    menu=args.menu.resolve(strict=True)
    emulator=args.emulator.resolve(strict=True) if args.emulator else None
    if not (menu/'tools/sync-disk-format.py').is_file():
        parser.error('Pass the standalone XuluMenu checkout')
    # Formatter changes flow from nrioTool to XuluMenu before the other mirrors.
    run(menu,sys.executable,'tools/sync-disk-format.py',ROOT,'--check')
    mirrors(menu,emulator,args.sync)
    package=runpy.run_path(str(TOOLS/'package-xulu.py'))
    package['verify_driver'](ROOT,VENDOR)
    if args.sources_only: return
    disk=package['firmware_path'](menu,args.firmware)
    if args.build:
        run(menu,'make','all')
        if args.firmware=='historical':
            run(menu,'make','release-firmware')
        run(ROOT,'make',f'NRIO_XULUDISK_FILE={disk}')
    files=package['nitro_files']((ROOT/'nrioTool.nds').read_bytes())
    if 'XuluDisk-063.nds' not in files:
        raise ValueError('No bundled XuluDisk. Run again with --build.')
    package['verify_disk'](menu,args.firmware,files['XuluDisk-063.nds'])
    for name,embedded in [('xmenu.dat','xmenu.dat'),('xulumenu.dsi','xulumenu.dsi')]:
        if files[embedded] != (menu/name).read_bytes():
            raise ValueError('Bundled file differs: '+name)
    run(ROOT,sys.executable,'tests/bank-bundle.py')
    for script in ('file-menu','game-maps','format-legacy'):
        run(ROOT,'sh','tests/'+script+'.sh')
    run(ROOT,'sh','tests/xuludisk-recovery.sh','--bundled','nrioTool.nds')
    if emulator:
        run(emulator,'bash','tools/ncard/format-test.sh')
        run(emulator,'bash','tools/ncard/test.sh')
    print('Stack verified with '+args.firmware+' firmware')


if __name__=='__main__':
    main()
