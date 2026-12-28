#!/usr/bin/env bash
set -euo pipefail

project=$(cd -- "$(dirname -- "$0")/.." && pwd)
upstream=${NX2_RELINK_SOURCE:-"$HOME/.local/opt/nx2-relink-0.1.12"}
sdk=${DEVKITPRO:-"$upstream/devkitpro"}
scratch=$(mktemp -d /tmp/brerun-profile-check.XXXXXXXX)
trap 'rm -rf -- "$scratch"' EXIT

python3 "$project/adapt_runtime.py" "$upstream" "$scratch/runtime"
for unit in main svc preselected; do
    "$sdk/devkitA64/bin/aarch64-none-elf-gcc" -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft \
        -fPIE -O2 -Wall -ffunction-sections -fdata-sections -D__SWITCH__ -D__SWITCH2__ -DNX2_GAME_MB=8192 \
        '-DNX2_VERSION="0.1.12-iz2s"' -I"$sdk/libounce/include" -I"$sdk/portlibs/switch2/include" \
        -I"$project/src" -I"$scratch/runtime" -c "$scratch/runtime/$unit.c" -o "$scratch/$unit.o"
done

for test in direct_profile_ipc direct_profile_capture; do
    cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -no-pie \
        -isystem "$sdk/libounce/include" -I"$scratch/runtime" \
        "$project/tests/$test.c" "$scratch/runtime/preselected.c" -o "$scratch/$test"
    ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 "$scratch/$test"
done

for test in memory_learning reported_memory; do
    cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -no-pie \
        -ffunction-sections -fdata-sections -I"$project/src" "$project/tests/$test.c" \
        "$project/src/settings.c" "$project/src/memory_learning.c" -Wl,--gc-sections -o "$scratch/$test"
    UBSAN_OPTIONS=halt_on_error=1 "$scratch/$test"
    echo "PASS $test"
done
