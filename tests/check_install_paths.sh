#!/usr/bin/env bash
set -euo pipefail
project=$(cd -- "$(dirname -- "$0")/.." && pwd)
test_dir=$(mktemp -d /tmp/brerun-paths.XXXXXXXX)
trap 'rm -rf -- "$test_dir"' EXIT
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -DIZ_HAS_SWITCH1 \
  -fsanitize=address,undefined -ffunction-sections -fdata-sections -I"$project/src" \
  "$project/tests/install_paths.c" "$project/src/settings.c" "$project/src/save_backup.c" \
  -Wl,--gc-sections -o "$test_dir/paths"
(
  cd "$test_dir"
  ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 ./paths
)
python3 "$project/tests/install_manifest.py"
