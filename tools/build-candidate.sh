#!/usr/bin/env bash
# Clean, matched development kit. Run under Linux or the devkitPro MSYS2 shell.
set -euo pipefail
if [[ $# != 3 ]]; then
    echo "Usage: $0 XULUMENU_CHECKOUT LEGACY_LIBNDS NEW_DIRECTORY" >&2
    exit 2
fi
: "${DEVKITPRO:?Set DEVKITPRO}" "${DEVKITARM:?Set DEVKITARM}"
export PATH="$DEVKITARM/bin:$DEVKITPRO/tools/bin:$PATH"
tool=$(cd "$(dirname "$0")/.." && pwd)
menu=$(cd "$1" && pwd)
sdk=$(cd "$2" && pwd)
ports=$(cd "${PORTLIBS:-$DEVKITPRO/portlibs/nds}" && pwd)
for f in "$sdk/include/nds.h" "$sdk/lib/libnds7.a" "$sdk/lib/libnds9.a" "$sdk/lib/libfat.a" "$ports/lib/libz.a"; do
    if [[ ! -s $f ]]; then echo "Missing SDK file $f" >&2; exit 1; fi
done
if grep -q 'include.*calico.h' "$sdk/include/nds.h"; then
    echo "Select legacy libnds with libfat. The Calico SDK cannot build this release." >&2
    exit 1
fi
menu_rev=$(git -C "$menu" rev-parse HEAD)
tool_rev=$(git -C "$tool" rev-parse HEAD)
# GCC expands the support report build date from this UTC timestamp.
SOURCE_DATE_EPOCH=$(git -C "$tool" log -1 --format=%ct HEAD -- arm9)
export SOURCE_DATE_EPOCH
mkdir -- "$3"
cd "$3"
# Keep the checkouts for ELF inspection and linked tests. Never clean the user's trees.
checkout() {
    git -c core.autocrlf=false clone --quiet --no-hardlinks --no-checkout "$1" "$2"
    git -C "$2" -c core.autocrlf=false checkout --quiet --detach "$3"
}
checkout "$menu" menu "$menu_rev"
checkout "$tool" tool "$tool_rev"
options=("LIBNDS=$sdk" "PORTLIBS=$ports" "-j${JOBS:-2}")
make -C menu "${options[@]}" all
make -C tool "${options[@]}" NRIO_XULUDISK_FILE="$PWD/menu/XuluDisk.nds" all
python3 tool/tools/package-xulu.py menu SD.zip
python3 - "$menu_rev" "$tool_rev" <<'PY'
import hashlib, subprocess, sys, zipfile
from pathlib import Path
with zipfile.ZipFile('SD.zip') as archive:
    for line in archive.read('SHA256SUMS').decode().splitlines():
        digest, member = line.split(None, 1)
        if hashlib.sha256(archive.read(member)).hexdigest() != digest:
            raise SystemExit('Checksum mismatch for ' + member)
with open('candidate.txt', 'x', encoding='utf-8') as report:
    print('XuluMenu', sys.argv[1], file=report)
    print('nrioTool', sys.argv[2], file=report)
    print(subprocess.check_output(['arm-none-eabi-gcc','--version'], text=True).splitlines()[0], file=report)
    for name in ('menu/xmenu.dat','menu/xulumenu.dsi','menu/XuluDisk.nds','tool/nrioTool.nds','SD.zip'):
        print(hashlib.sha256(Path(name).read_bytes()).hexdigest(), name, sep='  ', file=report)
PY
cat candidate.txt
