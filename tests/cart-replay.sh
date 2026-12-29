#!/bin/sh
# Local CPU and filesystem tests only. No calls to the physical reader.
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
build() {
    "${HOST_CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Iarm9/source -Itests/mocks/archive "$@"
}
build tests/cart-probe.c arm9/source/cart/cart-probe.c -o "$tmp/probe"
"$tmp/probe"
build tests/check-cart-next.c -o "$tmp/next"
"$tmp/next"
python3 tests/cart-header.py
python3 tests/recovery-header.py
python3 tests/usb-handoff.py
python3 tests/nand-sector.py
sh tests/full-dump.sh
sh tests/format-legacy.sh
if [ "$#" -gt 0 ]; then
    build tests/legacy-nrio.c arm9/source/diagnostics/legacy-nrio.c -lz -o "$tmp/legacy"
    for image in "$@"; do
        "$tmp/legacy" "$image" >/dev/null
        python3 tests/legacy-device.py "$image"
    done
fi
