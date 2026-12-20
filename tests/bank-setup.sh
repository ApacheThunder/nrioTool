#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
unzip -p assets/starter.zip xmenu.dat > "$t/stock"
unzip -p assets/starter.zip DSYSTEM/SAVETYPE.SDB > "$t/starter"
cc -std=gnu11 -g -Wall -Wextra -Werror -O2 -Iarm9/source -fsanitize=address,undefined -no-pie \
 -DXULU_BANK_ROOT='"cart:/DSYSTEM/"' tests/bank-setup.c arm9/source/diagnostics/bank-files.c \
 arm9/source/diagnostics/bank-setup.c XuluMenu/arm9/source/native/banked.c \
 arm9/source/udisk/payload.c -ffunction-sections -Wl,--gc-sections,--wrap=rename -lz -o "$t/test"
(cd "$t"; MENU="$t/stock" ./test "$t/starter" "$@")
