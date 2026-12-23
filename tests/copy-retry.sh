#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
t=$(mktemp -d)
trap 'rm -r "$t"' EXIT
d=arm9/source/file-browser
echo '#include <stdbool.h>
bool nrio_read_save_window(unsigned char *out){(void)out; return false;}' >"$t/stub.c"
compile() {
 cc -std=gnu11 -Wall -Wextra -Werror -O2 -Iarm9/source "$d/file-transfer.c" "$d/save-export.c" "$@"
}
cc -std=gnu11 -Wall -Wextra -Werror -O2 -Iarm9/source tests/transfer-eta.c -o "$t/eta"
"$t/eta"
compile tests/save-export.c -o "$t/export"
compile tests/folder-copy.c "$d/folder-copy.c" "$t/stub.c" -o "$t/folder"
compile tests/copy-retry.c "$t/stub.c" -Wl,--wrap=read,--wrap=write,--wrap=fsync,--wrap=rename,--wrap=unlink -o "$t/retry"
mkdir "$t/a" "$t/b" "$t/c"
"$t/export" "$t/a"
"$t/folder" "$t/b"
(cd "$t/c" && "$t/retry")
sh tests/driver-ecc.sh
cc -std=gnu11 -Wall -Wextra -Werror -O2 -Iarm9/source tests/copy-index.c arm9/source/cart/launch-check.c -o "$t/index"
(cd "$t" && ./index)
