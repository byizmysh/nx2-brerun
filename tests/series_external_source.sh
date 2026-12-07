#!/usr/bin/env bash
set -eu
cd "$(dirname "$0")/.."
tempdir=$(mktemp -d)
trap 'rm -rf -- "$tempdir"' EXIT
cc -std=gnu11 -Wall -Wextra -Werror -fsanitize=address,undefined -no-pie -ffunction-sections -fdata-sections -Isrc \
   tests/external_source.c src/external_source.c src/nup.c src/virtual_romfs.c -Wl,--gc-sections -lzstd -o "$tempdir/test"
ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 "$tempdir/test"
