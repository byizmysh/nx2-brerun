#!/usr/bin/env bash
set -euo pipefail
project=$(cd -- "$(dirname -- "$0")/.." && pwd)
d=$(mktemp -d "${TMPDIR:-/tmp}/brerun-storage.XXXXXXXX")
trap 'rm -rf -- "$d"' EXIT
python3 "$project/tools/embed_assets.py" "$d"
# The storage fixture needs the save assets. The separate hbmenu test checks the launcher.
if [[ -n ${BR_HB_ASSETS:-} ]]; then
    cp "$BR_HB_ASSETS"/{br-hb.nro,nx2-brerun-icon.jpg} "$d/"
else
    touch "$d"/{br-hb.nro,nx2-brerun-icon.jpg}
fi
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -ffunction-sections -fdata-sections -I"$project/src" \
    "$project/tests/storage.c" "$project/src/storage.c" "$project/src/settings.c" \
    "$project/src/nup_parts.c" -Wl,--gc-sections -o "$d/storage"
(cd "$d" && ./storage)
c++ -std=gnu++20 -O1 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -I"$project/src" \
    -c "$project/src/layered/modsets.cpp" -o "$d/space-modsets.o"
cc -std=gnu11 -O1 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -I"$project/src" \
    "$project/tests/preparation_space.c" "$project/src/layered/preparation_space.c" "$project/src/layered/session_space.c" \
    "$project/src/save_history.c" "$project/src/settings.c" "$project/src/layered/save_slot.c" "$project/src/embedded_assets.c" "$project/src/embedded_assets.s" -Wa,-I"$d" "$d/space-modsets.o" -lstdc++ -Wl,--gc-sections -o "$d/space-check"
mkdir "$d/space-fixture"
(cd "$d/space-fixture" && "$d/space-check")
c++ -std=gnu++20 -O1 -g -Wall -Wextra -Werror -I"$project/src" \
    -c "$project/src/layered/prepared_exefs.cpp" -o "$d/prepared-exefs.o"
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -I"$project/src" \
    "$project/tests/storage_kit.c" "$project/src/storage_verify.c" "$d/prepared-exefs.o" -lstdc++ -lcrypto -o "$d/kit"
mkdir "$d/verify"
(cd "$d/verify" && "$d/kit")
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -I"$project/src" -c "$project/src/storage_verify.c" -o "$d/verify.o"
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -I"$project/src" -c "$project/tests/storage_cleanup.c" -o "$d/harness.o"
c++ -std=c++20 -O1 -g -Wall -Wextra -Werror -Wno-deprecated-declarations -I"$project/src" -I"$project/tests/save_audit_host" \
    "$project/src/layered/storage_cleanup.cpp" "$d/verify.o" "$d/harness.o" "$d/prepared-exefs.o" \
    -Wl,--wrap=rename,--wrap=unlink,--wrap=fsync -lcrypto -o "$d/cleanup"
for scenario in split borrowed pin session foreign modern_record links source space intent parked undo partial changed_receipt changed_source changed_copy parked_foreign newkit automatic; do
    mkdir "$d/$scenario"
    (cd "$d/$scenario" && "$d/cleanup" "$scenario")
done
echo 'Prepared-copy cleanup: original imports, both save layouts, pinned and active games, changed contents, disk-full, interrupted state and rollback passed.'
python3 "$project/tests/prepared_replacement.py"
python3 "$project/tests/archive_parts_mixed.py"
python3 "$project/tests/series_sd_parts.py"
