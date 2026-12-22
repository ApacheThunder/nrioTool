#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
d=arm9/nrio-driver
t=$(mktemp -d)
trap 'rm -r "$t"' EXIT
mkdir "$t/nds"
cat >"$t/nds/card.h" <<'H'
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
extern volatile u32 REG_ROMCTRL, REG_CARD_DATA_RD;
#define CARD_DATA_READY (1u<<23)
#define CARD_BUSY (1u<<31)
#define DTCM_BSS
#define ALIGN(n) __attribute__((aligned(n)))
H
cp "$t/nds/card.h" "$t/nds/ndstypes.h"
# Static buffers in the low address range for the ARM driver's 32-bit ABI.
cc -std=c11 -O2 -no-pie -Wno-pointer-to-int-cast -Wno-int-to-pointer-cast -ffunction-sections -Wl,--gc-sections \
 -I"$t" -I"$d" tests/driver-ecc.c \
 "$d/dldi/interface.c" "$d/ftl/sector_io.c" "$d/ftl/sector_read.c" "$d/ftl/state.c" \
 "$d/card/fifo.c" "$d/nand/ecc.c" "$d/nand/util.c" -o "$t/check"
"$t/check"
# Compile the actual lookup independently of the NAND I/O routines.
sed '/^void nrio_load_zone(void)/,/^}/c\void nrio_load_zone(void) { if (nrio_cached_logical_page != UINT32_MAX) __builtin_trap(); }' "$d/ftl/mapping.c" >"$t/lookup.c"
cc -std=c11 -O2 -no-pie -ffunction-sections -Wl,--gc-sections -I"$t" -I"$d" -I"$d/ftl" \
 tests/menu-chunk.c "$t/lookup.c" "$d/ftl/state.c" -o "$t/map"
"$t/map"
