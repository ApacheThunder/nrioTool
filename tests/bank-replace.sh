#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
t=$(mktemp -d)
trap 'rm -r "$t"' EXIT
unzip -p assets/starter.zip xmenu.dat > "$t/stock"
if [ -n "${1:-}" ]; then save=$(realpath "$1"); else
    save="$t/save"
    python3 -c 'import sys;sys.stdout.buffer.write(bytes(range(256))*1024+bytes(reversed(range(256)))*1024)' > "$save"
fi
cc -std=gnu11 -g -Wall -Wextra -Werror -O2 -Iarm9/source -fsanitize=address,undefined -no-pie \
 -DNRIO_BANK_REPLACE -DXULU_BANK_ROOT='"cart:/DSYSTEM/"' tests/bank-replace.c arm9/source/diagnostics/bank-files.c \
 arm9/source/diagnostics/bank-setup.c XuluMenu/arm9/source/native/banked.c XuluMenu/arm9/source/native/bank-patch.c \
 arm9/source/udisk/payload.c -ffunction-sections -Wl,--gc-sections,--wrap=rename -lz -o "$t/test"
(cd "$t"; MENU="$t/stock" ./test "$save")
