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
