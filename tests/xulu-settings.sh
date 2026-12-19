#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
t=$(mktemp -d)
trap 'rm -r "$t"' EXIT
g++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -no-pie tests/xulu-settings.cpp XuluMenu/arm9/source/browser-state.cpp -o "$t/test"
(cd "$t" && ./test)
