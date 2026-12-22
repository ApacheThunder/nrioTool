#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
t=$(mktemp -d)
trap 'rm -r "$t"' EXIT
flags="-Wall -Wextra -Werror -fsanitize=address,undefined"
gcc $flags -c arm9/source/udisk/menu/udisk-setup-io.c -o "$t/io.o"
g++ -std=c++17 $flags -no-pie tests/file-menu.cpp "$t/io.o" -Wl,--wrap=rename,--wrap=fopen,--wrap=mkdir,--wrap=unlink -lz -o "$t/test"
unzip -p assets/starter.zip xmenu.dat > "$t/stock"
rom="$PWD/XuluMenu/xmenu.dat"
(cd "$t" && ./test "$rom" "$t/stock")
if [ -n "${NRIO_ARCHIVE:-}" ]; then
    for archive in 'NeoFlash/MK5/Firmware/MK5_v1.45_v2.56.zip' \
                   'DS Fire Link/Firmware/DS_Fire_Link_v1.45_v2.55.rar' \
                   'DS Linker/Firmware/DSLinker_xMenu_v2.55.zip' \
                   'N-Card/Firmware/NCard_xMenu_v2.55_v27.zip'; do
        dir=$(mktemp -d "$t/archived-XXXXXX")
        member=xmenu.dat
        case "$archive" in N-Card/*) member=nand_stable_27/xmenu.dat ;; esac
        bsdtar -xOf "$NRIO_ARCHIVE/$archive" "$member" > "$dir/stock.dat"
        (cd "$dir" && ../test "$rom" "$t/stock" stock.dat)
    done
fi
