#!/usr/bin/env bash
# Host checks only. The argument is the unchanged upstream standin NSO.
set -euo pipefail
project=$(cd -- "$(dirname -- "$0")/.." && pwd)
module=${1:?Usage: tests/check_sd_saves.sh /absolute/path/to/standin.nso}
test_dir=$(mktemp -d /tmp/brerun-sd-checks.XXXXXXXX)
trap 'rm -rf -- "$test_dir"' EXIT
# LeakSanitizer cannot inspect threads under the desktop ptrace sandbox.
export ASAN_OPTIONS=detect_leaks=0
export UBSAN_OPTIONS=halt_on_error=1
cc -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    "$project/tests/sd_save_route.c" -o "$test_dir/route"
"$test_dir/route"
python3 "$project/tests/sd_save_runtime_report.py"
python3 "$project/tests/standin_upstream.py" "$module"
g++ -std=gnu++20 -O1 -g -Wall -Wextra -Wno-missing-field-initializers \
    -fsanitize=address,undefined -ffunction-sections -fdata-sections -I"$project/src" \
    -c "$project/src/layered/bridge.cpp" -o "$test_dir/bridge.o"
g++ -std=gnu++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -ffunction-sections -fdata-sections "$project/tests/sd_save_settings.cpp" \
    "$test_dir/bridge.o" -Wl,--gc-sections -o "$test_dir/settings"
"$test_dir/settings"
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -Wno-deprecated-declarations \
    -fsanitize=address,undefined -I"$project/tests/save_audit_host" \
    "$project/src/layered/save_audit.c" "$project/tests/save_audit_host.c" \
    -Wl,--wrap=fsync,--wrap=rename -lcrypto -o "$test_dir/audit"
mkdir "$test_dir/audit-data"
(
    cd "$test_dir/audit-data"
    "$test_dir/audit"
)
python3 "$project/tests/layered_sd_saves.py" "$module"
python3 "$project/tests/layered_file_return.py"
python3 "$project/tests/layered_language_return.py"
python3 "$project/tests/layered_stage_errors.py"
python3 "$project/tests/loader_root.py"
python3 "$project/tests/switch1_launch_ui.py"
python3 "$project/tests/switch1_donor_edition.py"
python3 "$project/tests/donor_architecture.py"
bash "$project/tests/check_install_paths.sh"

cc -D_POSIX_C_SOURCE=200809L -std=c11 -O1 -g -Wall -Wextra -Werror \
    -fsanitize=address,undefined -ffunction-sections -fdata-sections -I"$project/src" \
    "$project/tests/layered_save_snapshot.c" "$project/src/save_backup.c" \
    -Wl,--gc-sections -Wl,--wrap=fsync -Wl,--wrap=renameat2 -Wl,--wrap=readdir -lcrypto -o "$test_dir/snapshot"
"$test_dir/snapshot" "$test_dir/snapshot-work"
