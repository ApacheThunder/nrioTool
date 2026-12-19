#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
t=$(mktemp -d)
trap 'rm -r "$t"' EXIT
arm-none-eabi-as tools/city-verify.s -o "$t/code.o"
arm-none-eabi-objcopy -O binary "$t/code.o" "$t/code"
python3 - "$t/code" <<'PY'
import sys,struct,pathlib
code=pathlib.Path(sys.argv[1]).read_bytes()[0x234:0x320]
assert len(code)==236
pathlib.Path('arm9/source/native/city-verify.inc').write_text(''.join(
    '    0x%08xu,\n'%i for i in struct.unpack('<59I',code)))
PY
