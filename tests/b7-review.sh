#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
g++ -std=c++17 -Iarm9/source -Wall -Wextra -Werror -fsanitize=address,undefined -no-pie tests/b7-review.cpp -o "$tmp/test"
(cd "$tmp" && ./test "$@")
