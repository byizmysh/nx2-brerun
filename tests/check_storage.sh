#!/usr/bin/env bash
set -euo pipefail
project=$(cd -- "$(dirname -- "$0")/.." && pwd)
d=$(mktemp -d "${TMPDIR:-/tmp}/brerun-storage.XXXXXXXX")
trap 'rm -rf -- "$d"' EXIT
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -ffunction-sections -fdata-sections -I"$project/src" \
    "$project/tests/storage.c" "$project/src/storage.c" "$project/src/settings.c" \
    "$project/src/nup_parts.c" -Wl,--gc-sections -o "$d/storage"
(cd "$d" && ./storage)
