#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cc -std=gnu11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
    -no-pie -ffunction-sections -fdata-sections -Isrc tests/external_speed.c src/external_source.c \
    -Wl,--gc-sections,--wrap=clock_gettime -o "$work/speed"
ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 "$work/speed"
