#!/usr/bin/env bash
set -euo pipefail
project=$(cd -- "$(dirname -- "$0")/.." && pwd)
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/brerun-history.XXXXXXXX")
trap 'rm -rf -- "$test_dir"' EXIT
g++ -std=gnu++20 -O1 -g -Wall -Wextra -Wno-missing-field-initializers -ffunction-sections -fdata-sections \
    -I"$project/src" -c "$project/src/layered/bridge.cpp" -o "$test_dir/bridge.o"
g++ -std=gnu++20 -O1 -g -Wall -Wextra -ffunction-sections -fdata-sections \
    -I"$project/src" -c "$project/src/layered/modsets.cpp" -o "$test_dir/modsets.o"
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -ffunction-sections -fdata-sections \
    -I"$project/src" "$project/tests/save_history_ui.c" "$project/src/save_history.c" \
    "$project/src/settings.c" "$project/src/save_history_settings.c" "$project/src/save_backup.c" \
    "$project/src/layered/save_slot.c" "$test_dir/bridge.o" "$test_dir/modsets.o" -lstdc++ -lcrypto -pthread -Wl,--gc-sections \
    -Wl,--wrap=fsync -Wl,--wrap=readdir -Wl,--wrap=renameat2 -Wl,--wrap=statvfs -o "$test_dir/history"
(cd "$test_dir" && ./history)
mkdir "$test_dir/blocked-kai" "$test_dir/blocked-iz" "$test_dir/list" "$test_dir/alias-kai" "$test_dir/alias-iz"
mkdir "$test_dir/self-kai" "$test_dir/self-iz"
mkdir "$test_dir/retained-kai" "$test_dir/retained-iz"
(cd "$test_dir/list" && ../history --lists)
(cd "$test_dir/blocked-kai" && ../history --blocked)
(cd "$test_dir/blocked-iz" && ../history --blocked-iz)
(cd "$test_dir/alias-kai" && ../history --alias-kai)
(cd "$test_dir/alias-iz" && ../history --alias-iz)
(cd "$test_dir/self-kai" && ../history --self-kai)
(cd "$test_dir/self-iz" && ../history --self-iz)
(cd "$test_dir/retained-kai" && ../history --retained-kai)
(cd "$test_dir/retained-iz" && ../history --retained-iz)
python3 "$project/tests/save_history_profiles.py" "$test_dir/history"
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -ffunction-sections -fdata-sections \
    -I"$project/src" "$project/tests/layered_save_snapshot.c" "$project/src/save_backup.c" \
    -Wl,--gc-sections -Wl,--wrap=fsync -Wl,--wrap=renameat2 -lcrypto -o "$test_dir/snapshot"
"$test_dir/snapshot" "$test_dir/tree"
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -ffunction-sections -fdata-sections \
    -I"$project/src" "$project/tests/save_export_inventory.c" "$project/src/save_history.c" \
    "$project/src/save_backup.c" -Wl,--gc-sections -Wl,--wrap=readdir -Wl,--wrap=opendir \
    -Wl,--wrap=open -Wl,--wrap=fsync -Wl,--wrap=renameat2 -o "$test_dir/export"
mkdir "$test_dir/export-tree"
(cd "$test_dir/export-tree" && "$test_dir/export")
