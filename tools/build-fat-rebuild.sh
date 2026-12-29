#!/bin/sh
set -eu
root=$(dirname "$0")/..
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
src=$root/arm9/source
# The host checker only needs the CRC32 routine from zlib.
cat >"$tmp/zlib.h" <<'C'
#include <stdint.h>
#ifdef _WIN32
#include <io.h>
#define fsync _commit
#endif
static inline uint32_t crc32(uint32_t crc,const uint8_t *data,unsigned size) {
    crc=~crc;
    while (size--) {
        crc^=*data++;
        for (unsigned j=0;j<8;j++) crc=(crc>>1)^((crc&1)?0xedb88320u:0);
    }
    return ~crc;
}
C
"${CC:-cc}" -std=gnu11 -O2 -I"$tmp" -c "$src/diagnostics/fat-audit.c" -o "$tmp/check.o"
"${CXX:-c++}" -std=c++17 -O2 -Wall -Wextra -Werror -I"$src" "$root/tools/fat-rebuild.cpp" "$tmp/check.o" "$@" -o fat-rebuild
