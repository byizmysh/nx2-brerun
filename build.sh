#!/usr/bin/env bash
set -euo pipefail

project=$(cd -- "$(dirname -- "$0")" && pwd)
workspace=$(cd -- "$project/../.." && pwd)
name=nx2-brerun
title='NX2 BreRun'
test_install=false
if [[ ${1:-} == --test-nro ]]; then
    test_install=true
    title='NX2 BreRun Test'
    shift
fi
version=1.3
app_flags=("-DIZ_NUP_TITLE=\"$title\"" "-DIZ_NUP_VERSION=\"$version\"")
if "$test_install"; then app_flags+=(-DIZ_BRERUN_TEST_INSTALL); fi
upstream=${NX2_RELINK_SOURCE:-"$HOME/.local/opt/nx2-relink-0.1.12"}
release=false
default_output="$workspace/outputs/$name"
if [[ ${1:-} == --release ]]; then
    release=true
    default_output="$project/dist"
    shift
fi
output=${1:-"$default_output"}
sdk=${DEVKITPRO:-"$upstream/devkitpro"}
export DEVKITPRO="$sdk" DEVKITA64="$sdk/devkitA64"
zstd=${IZ2S_ZSTD_ROOT:-"$workspace/modules/kaihen-sd-loader"}
zstd_include=${IZ2S_ZSTD_INCLUDE:-"$zstd/vendor/zstd/lib"}
zstd_lib=${IZ2S_ZSTD_LIB:-"$zstd/build/libzstd.a"}
stb=${IZ2S_STB_INCLUDE:-"$workspace/modules/kaihen-sd-loader/vendor/seedswap/seedswap/source/vendor"}
python=${IZ2S_PYTHON:-"$upstream/.venv/bin/python"}
font=${IZ2S_UI_FONT:-/usr/share/fonts/noto/NotoSans-Bold.ttf}
font_cjk=${IZ2S_CJK_FONT:-/usr/share/fonts/noto-cjk/NotoSansCJK-Bold.ttc}
font_regular=${IZ2S_REGULAR_FONT:-/usr/share/fonts/noto/NotoSans-Regular.ttf}
compiler="$sdk/devkitA64/bin/aarch64-none-elf-gcc"
cxx="$sdk/devkitA64/bin/aarch64-none-elf-g++"
tools="$sdk/tools/bin"
mkdir -p "$output"
output=$(cd "$output" && pwd)
build=$(mktemp -d "$output/.build.XXXXXXXX")
trap 'rm -r -- "$build"' EXIT

standin="$project/standin/standin.nso"
"$python" "$project/standin/verify_blob.py" "$standin"
asset_args=()
if [[ -n ${IZ_SWITCH1_SOURCE:-} ]]; then asset_args=(--switch1-source "$IZ_SWITCH1_SOURCE"); fi
"$python" "$project/tools/embed_assets.py" "$build" "${asset_args[@]}"

"$python" "$project/adapt_runtime.py" "$upstream" "$build/runtime"
atlas="$build/$name-atlas.bin"
brand="$build/$name-icon.jpg"
header_brand="$build/$name-icon-70.png"
compact_brand="$build/$name-icon-47.png"
nro="$build/$name.nro"
"$python" "$project/font.py" "$font" "$font_cjk" "$font_regular" "$build/font.h" "$atlas"
"$python" "$project/icon.py" "$project/assets/icon.png" "$brand" "$header_brand" "$compact_brand"
"$python" "$project/tools/build_mod_archive.py" "$sdk" "$build/libarchive"
common=(-march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE)
compile=(-O2 -g -Wall -ffunction-sections -fdata-sections -D__SWITCH__ -D__SWITCH2__ -DNX2_GAME_MB=8192 -DBR_RECORD_HEAP
  '-DNX2_VERSION="0.1.12-iz2s"' "${app_flags[@]}"
  "-ffile-prefix-map=$project=." "-ffile-prefix-map=$build=." "-ffile-prefix-map=$stb=stb"
  "-ffile-prefix-map=$zstd_include=zstd" "-ffile-prefix-map=$sdk=devkitpro"
  -I"$sdk/libounce/include" -I"$sdk/portlibs/switch2/include"
  -I"$project/src" -I"$build/runtime" -I"$build" -I"$zstd_include" -isystem "$stb")

# A stock hbmenu entry hands off a single game ID to the installed BreRun.
"$compiler" "${common[@]}" "${compile[@]}" -Os "$project/tools/hbmenu/shortcut.c"     -specs="$sdk/libounce/switch.specs" -L"$sdk/libounce/lib" -lnx -o "$build/hb.elf"
"$tools/elf2nro" "$build/hb.elf" "$build/br-hb.nro"

switch1_libs=()
if [[ -n ${IZ_SWITCH1_SOURCE:-} ]]; then
    : "${NXBR_NATIVE_SHADER_COMPILER:?Set the r129 Maxwell compiler archive}"
    export NX2_RELINK_SOURCE="$upstream"
    unset NXBR_MOVIE_FFMPEG  # Disable the optional r129 software movie backend even in inherited builds.
    export IZ2S_ZSTD_INCLUDE="$zstd_include" IZ2S_ZSTD_LIB="$zstd_lib" IZ2S_STB_INCLUDE="$stb" IZ2S_PYTHON="$python"
    BR_TEST=0
    if "$test_install"; then BR_TEST=1; fi
    BR_TEST="$BR_TEST" "$python" "$project/tools/build_game_engine.py" "$build" "$version"
    "$python" "$project/src/switch1/link.py" "$IZ_SWITCH1_SOURCE" "$build" "$sdk/devkitA64" "$atlas"
    compile+=(-DIZ_HAS_SWITCH1 -DIZ_DIRECT_ENGINE -I"$build/r129/src")
    switch1_libs=("$build/r129.o" "$NXBR_NATIVE_SHADER_COMPILER" "$sdk/portlibs/switch/lib/liblz4.a"
        "-L$sdk/portlibs/switch/lib" -lz -pthread)
fi

# Both frontends have verified the same raw tables. Only the UI needs non-ASCII masks.
"$python" "$project/tools/pack_font.py" "$build/font.h" "$atlas"
objects=()
for source in "$project"/src/*.{c,s} "$build"/runtime/*.{c,s} "$project"/src/layered/*.c "$project/src/layered/upstream/lfs_run.c" "$project"/src/usb/*.c "$project"/src/usb/fatfs/*.c; do
    object="$build/$(basename "$source").o"
    extra_headers=()
    if [[ $source == */src/usb/* ]]; then extra_headers=(-I"$project/src/usb"); fi
    if [[ $source == */font_pages.c || $source == */lfs_run.c || $source == */transfer.c || $source == */save_backup.c || $source == */home_catalog.c || $source == */art_download.c || $source == */release_download.c || $source == */hb_shortcuts.c || $source == */kaihen_status.c ]]; then extra_headers=(-idirafter "$sdk/portlibs/switch/include"); fi
    "$compiler" "${common[@]}" "${compile[@]}" "${extra_headers[@]}" -Wa,-I"$build" -c "$source" -o "$object"
    objects+=("$object")
done
for source in "$project"/src/layered/*.cpp "$project"/src/layered/upstream/*.cpp "$project"/src/layered/kaihen_config/config.cpp; do
    object="$build/$(basename "$source").cpp.o"
    archive_headers=()
    if [[ $source == */modimport.cpp ]]; then archive_headers=(-I"$build/libarchive/libarchive-3.8.9/libarchive" -idirafter "$sdk/portlibs/switch/include"); fi
    "$cxx" "${common[@]}" "${compile[@]}" "${archive_headers[@]}" -std=gnu++20 -fno-exceptions -fno-rtti -c "$source" -o "$object"
    objects+=("$object")
done
if [[ -n ${IZ_SWITCH1_SOURCE:-} ]]; then
    hooks=(__libnx_initheap __libnx_exception_handler __wrap___libnx_exception_entry __wrap_svcBreak
        __wrap_svcExitProcess __wrap_svcReturnFromException __wrap_abort __wrap_svcExitThread)
    for hook in "${hooks[@]}"; do printf '%s nx2_%s\n' "$hook" "$hook"; done > "$build/nx2.symbols"
    for object_source in main.c loader.c fault_entry.s hostend.c; do
        "$sdk/devkitA64/bin/aarch64-none-elf-objcopy" --redefine-syms "$build/nx2.symbols" "$build/$object_source.o"
    done
    "$compiler" "${common[@]}" "${compile[@]}" -c "$project/src/switch1/dispatch.c" -o "$build/switch_dispatch.o"
    "$compiler" "${common[@]}" -c "$project/src/switch1/hooks.S" -o "$build/switch_hooks.o"
    "$compiler" "${common[@]}" -Wa,-I"$build" -c "$project/src/switch1/engine.s" -o "$build/engine.o"
    compat="$build/direct/menu/source"
    # First-run setup also needs streaming compression.
    zstd_lib="$sdk/portlibs/switch/lib/libzstd.a"
    "$compiler" "${common[@]}" "${compile[@]}" -c "$compat/compat_core.c" -o "$build/br_compat_core.o"
    "$cxx" "${common[@]}" "${compile[@]}" -std=gnu++20 -fno-exceptions -fno-rtti -c "$compat/compat_extract.cpp" -o "$build/br_compat_extract.o"
    objects+=("$build/switch_dispatch.o" "$build/switch_hooks.o" "$build/engine.o" "$build/br_compat_core.o" "$build/br_compat_extract.o")
fi
"$cxx" "${common[@]}" -g -o "$build/library.elf" "${objects[@]}" \
    -specs="$sdk/libounce/switch.specs" -L"$sdk/libounce/lib" -L"$sdk/portlibs/switch2/lib" \
    "${switch1_libs[@]}" "$sdk/portlibs/switch/lib/libminizip.a" "$build/libarchive/build/libarchive/libarchive.a" \
    "$sdk/portlibs/switch/lib/libcurl.a" "$sdk/portlibs/switch/lib/libexpat.a" "$sdk/portlibs/switch/lib/libjson-c.a" "$sdk/portlibs/switch/lib/liblzma.a" "$sdk/portlibs/switch/lib/libbz2.a" "$sdk/portlibs/switch/lib/libz.a" "$zstd_lib" -lEGL -lGLESv2 -lglapi -ldrm_nouveau -lnx -lm \
    -Wl,--gc-sections,--wrap=__libnx_exception_entry,--wrap=svcBreak,--wrap=svcExitProcess,--wrap=svcReturnFromException,--wrap=abort,--wrap=svcExitThread

"$tools/nacptool" --create "$title" IZMYSH "$version" "$build/library.nacp"
"$tools/elf2nro" "$build/library.elf" "$nro" \
    "--icon=$brand" "--nacp=$build/library.nacp"
"$python" - "$nro" "$atlas" "$brand" "$header_brand" "$compact_brand" "$build/brerun-standin.bin" "$build/brerun-device.bin" "$build/brerun-addon.bin" "$build/brerun-ovl32.bin" <<'PY'
from pathlib import Path
import struct
import sys

program, atlas, brand, *resources = (Path(path).read_bytes() for path in sys.argv[1:])
if b"faulttest" in program:
    sys.exit("A development crash self-test is still present in the NRO.")
ro_offset, ro_size = struct.unpack_from("<II", program, 0x28)
if program.find(atlas, ro_offset, ro_offset + ro_size) < 0:
    sys.exit("The generated font atlas is missing from the NRO read-only segment.")
if any(program.find(icon, ro_offset, ro_offset + ro_size) < 0 for icon in resources):
    sys.exit("An embedded icon or save module is missing from the NRO read-only segment.")
image_end = struct.unpack_from("<I", program, 0x18)[0]
if program[image_end:image_end + 4] != b"ASET":
    sys.exit("The NRO has no asset section.")
offset, size = struct.unpack_from("<QQ", program, image_end + 8)
if program[image_end + offset:image_end + offset + size] != brand:
    sys.exit("The NRO launcher icon differs from the generated icon.")
PY
if [[ -n ${IZ_SWITCH1_SOURCE:-} ]]; then
    "$python" - "$nro" "$build/nx2-game.nro" <<'PYENGINE'
from pathlib import Path
import sys
program, engine = (Path(path).read_bytes() for path in sys.argv[1:])
if program.count(engine) != 1:
    sys.exit("The embedded Direct loader does not match the verified build.")
PYENGINE
fi
if "$test_install"; then
    install -m 0644 "$nro" "$output/nx2-brerun-test-v$version.nro"
    exit 0
fi
# The executable is self-contained; the optional release ZIP supplies only the kaiHEN path and licences.
install -m 0644 "$nro" "$output/$name-v$version.nro"
if "$release"; then
    "$python" "$project/tools/package_kaihen.py" "$nro" "$build/licenses" "$output/$name-v$version.zip"
fi
