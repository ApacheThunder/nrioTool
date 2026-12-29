#!/bin/sh
set -eu
root=$(realpath "$(dirname "$0")/..")
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
cd "$d"
mkdir nds sd:
cat >nds.h <<'H'
#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
#define KEY_A 1
#define KEY_B 2
#define KEY_X 4
#define KEY_Y 8
#define KEY_R 16
static inline bool isDSiMode(void) {return true;}
static inline void scanKeys(void) {}
static inline void swiWaitForVBlank(void) {}
unsigned keysDown(void);
static inline unsigned keysHeld(void){return 0;}
H
echo '#include <nds.h>' >nds/card.h
cat >nds/disc_io.h <<'H'
typedef struct {
 bool (*readSectors)(unsigned,unsigned,void *);
 bool (*writeSectors)(unsigned,unsigned,const void *);
} DISC_INTERFACE;
H
cc -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -O2 -I. -I"$root/arm9/source" \
 -ffunction-sections -fdata-sections -Wl,--gc-sections -fsanitize=address,undefined -no-pie \
 "$root/tests/fat-screen.c" "$root/arm9/source/diagnostics/fat-audit.c" "$root/arm9/source/udisk/runtime.c" -lz -o screen
./screen
