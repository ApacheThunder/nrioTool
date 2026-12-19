#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
cc -std=gnu11 -O2 -Wall -Wextra -Werror -ffunction-sections -Wl,--gc-sections -Iarm9/source \
 tests/health-report.c arm9/source/diagnostics/nand-health.c arm9/source/udisk/runtime.c \
 arm9/source/udisk/payload.c -o "$t/health"
"$t/health"
