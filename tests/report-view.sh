#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
c++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -no-pie -Iarm9/source tests/report-view.cpp -o "$t/report"
"$t/report"
