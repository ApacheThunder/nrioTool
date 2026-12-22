#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
c++ -std=c++17 -Wall -Wextra -Werror -Iarm9/source tests/disk-save-view.cpp -o "$t/view"
"$t/view"
