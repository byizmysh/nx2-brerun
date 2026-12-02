#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=gnu11 -ffunction-sections -fdata-sections -I src -c src/settings.c -o "$tmp/settings.o"
g++ -std=c++17 -Wall -Wextra -Werror -I src tests/layered_mods.cpp src/layered/modsets.cpp src/layered/modfiles.cpp "$tmp/settings.o" -Wl,--gc-sections -o "$tmp/test"
"$tmp/test" "$tmp/card"
