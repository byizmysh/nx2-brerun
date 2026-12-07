#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cc -std=gnu11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
    -no-pie -ffunction-sections -fdata-sections -Isrc tests/external_sample.c src/external_source.c \
    -Wl,--gc-sections -lcrypto -o "$work/sample"
ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 "$work/sample"
