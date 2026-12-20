#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cc -std=c11 -O1 -g -Wall -Wextra -Werror -fno-omit-frame-pointer -pthread \
    -fsanitize=address,undefined -fno-sanitize-recover=all -no-pie test.c -o "$tmp/session"
timeout 20 "$tmp/session"
