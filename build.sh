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
version=0.9.0-195
app_flags=("-DIZ_NUP_TITLE=\"$title\"" "-DIZ_NUP_VERSION=\"$version\"")
if "$test_install"; then app_flags+=(-DIZ_BRERUN_TEST_INSTALL); fi
upstream=${NX2_RELINK_SOURCE:-"$HOME/.local/opt/nx2-relink-0.1.12"}
platform=${IZ2S_PLATFORM_SOURCE:-"$workspace/releases/IZ2S-0.5.0-full-local/work/source"}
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
compile=(-O2 -g -Wall -ffunction-sections -fdata-sections -D__SWITCH__ -D__SWITCH2__ -DNX2_GAME_MB=8192
  '-DNX2_VERSION="0.1.12-iz2s"' "${app_flags[@]}"
  "-ffile-prefix-map=$project=." "-ffile-prefix-map=$build=." "-ffile-prefix-map=$stb=stb"
  "-ffile-prefix-map=$zstd_include=zstd" "-ffile-prefix-map=$sdk=devkitpro"
  -I"$sdk/libounce/include" -I"$sdk/portlibs/switch2/include"
  -I"$project/src" -I"$build/runtime" -I"$build" -I"$zstd_include" -isystem "$stb")

switch1_libs=()
if [[ -n ${IZ_SWITCH1_SOURCE:-} ]]; then
    : "${NXBR_NATIVE_SHADER_COMPILER:?Set the r129 Maxwell compiler archive}"
    export NX2_RELINK_SOURCE="$upstream" NX2_FLOW_SOURCE="${NX2_FLOW_SOURCE:-$workspace/modules/nx2-flow-upstream-0.2.6}"
    export NXBR_MOVIE_FFMPEG="${NXBR_MOVIE_FFMPEG:-$sdk/portlibs/switch}"
    export IZ2S_ZSTD_INCLUDE="$zstd_include" IZ2S_ZSTD_LIB="$zstd_lib" IZ2S_STB_INCLUDE="$stb" IZ2S_PYTHON="$python"
    "$python" "$project/src/switch1/link.py" "$IZ_SWITCH1_SOURCE" "$build" "$sdk/devkitA64" "$atlas"
    compile+=(-DIZ_HAS_SWITCH1 -I"$build/r129/src")
    switch1_libs=("$build/r129.o" "$NXBR_NATIVE_SHADER_COMPILER" "$sdk/portlibs/switch/lib/liblz4.a"
        "-L$NXBR_MOVIE_FFMPEG/lib" -lavcodec -lswresample -lavutil -ldav1d -lz -pthread)
fi

objects=()
for source in "$project"/src/*.{c,s} "$build"/runtime/*.{c,s} "$project"/src/layered/*.c "$project/src/layered/upstream/lfs_run.c"; do
    object="$build/$(basename "$source").o"
    extra_headers=()
    if [[ $source == */transfer.c ]]; then extra_headers=(-idirafter "$sdk/portlibs/switch/include"); fi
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
    objects+=("$build/switch_dispatch.o" "$build/switch_hooks.o")
fi
"$cxx" "${common[@]}" -g -o "$build/library.elf" "${objects[@]}" \
    -specs="$sdk/libounce/switch.specs" -L"$sdk/libounce/lib" -L"$sdk/portlibs/switch2/lib" \
    "${switch1_libs[@]}" "$sdk/portlibs/switch/lib/libminizip.a" "$build/libarchive/build/libarchive/libarchive.a" \
    "$sdk/portlibs/switch/lib/liblzma.a" "$sdk/portlibs/switch/lib/libbz2.a" "$sdk/portlibs/switch/lib/libz.a" "$zstd_lib" -lEGL -lGLESv2 -lglapi -ldrm_nouveau -lnx -lm \
    -Wl,--gc-sections,--wrap=__libnx_exception_entry,--wrap=svcBreak,--wrap=svcExitProcess,--wrap=svcReturnFromException,--wrap=abort,--wrap=svcExitThread

"$tools/nacptool" --create "$title" IZ2S "$version" "$build/library.nacp"
"$tools/elf2nro" "$build/library.elf" "$nro" \
    "--icon=$brand" "--nacp=$build/library.nacp"
"$python" - "$nro" "$atlas" "$brand" "$header_brand" "$compact_brand" <<'PY'
from pathlib import Path
import struct
import sys

program, atlas, brand, *header_icons = (Path(path).read_bytes() for path in sys.argv[1:])
ro_offset, ro_size = struct.unpack_from("<II", program, 0x28)
if program.find(atlas, ro_offset, ro_offset + ro_size) < 0:
    sys.exit("The generated font atlas is missing from the NRO read-only segment.")
if any(program.find(icon, ro_offset, ro_offset + ro_size) < 0 for icon in header_icons):
    sys.exit("A generated header icon is missing from the NRO read-only segment.")
image_end = struct.unpack_from("<I", program, 0x18)[0]
if program[image_end:image_end + 4] != b"ASET":
    sys.exit("The NRO has no asset section.")
offset, size = struct.unpack_from("<QQ", program, image_end + 8)
if program[image_end + offset:image_end + offset + size] != brand:
    sys.exit("The NRO launcher icon differs from the generated icon.")
PY
if "$test_install"; then
    install -m 0644 "$nro" "$output/nx2-brerun-test-v$version.nro"
    exit 0
fi
if "$release"; then
    release_name="$name-v$version"
    zip="$build/$release_name.zip"
    "$python" - "$zip" "$nro" "$project" "$name" "${IZ_SWITCH1_SOURCE:-}" "$standin" "$version" <<'PY'
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile
import sys

output, program, project_root, name, switch1_source, standin, version = sys.argv[1:]
project = Path(project_root)
sys.path.insert(0, str(project / "tools"))
from release_manifest import write_manifest
folder = f"iz2s/modules/{name}"
with ZipFile(output, "w", compression=ZIP_DEFLATED) as bundle:
    bundle.write(program, f"{folder}/launcher.nro")
    bundle.write(program, f"{folder}/{name}.nro")
    bundle.write(program, f"switch/{name}/{name}.nro")
    for install_dir in (folder, f"switch/{name}"):
        bundle.write(standin, f"{install_dir}/standin.nso")
        bundle.write(project / "standin/LICENSE", f"{install_dir}/LICENSE-standin")
        bundle.write(project / "standin/SAVES.md", f"{install_dir}/SAVES.md")
        bundle.write(project / "standin/README.md", f"{install_dir}/README-standin.md")
        bundle.write(project / "standin/upstream.json", f"{install_dir}/standin-upstream.json")
        bundle.write(project / "CONSOLE_TEST.txt", f"{install_dir}/TEST-SD-SAVES.txt")
        for notice in ("LICENSE", "THIRD_PARTY_NOTICES.md", "THIRD_PARTY_LICENSES.txt"):
            bundle.write(project / notice, f"{install_dir}/{notice}")
        groups = ("common", "switch1") if switch1_source else ("common",)
        for group in groups:
            for notice in sorted((project / "licenses" / group).iterdir()):
                bundle.write(notice, f"{install_dir}/{notice.relative_to(project).as_posix()}")
        if switch1_source:
            source = Path(switch1_source)
            bundle.write(source / "LICENSE", f"{install_dir}/LICENSE-NX-BreRun")
            bundle.write(source / "vendor/seedswap-dump/LICENSE", f"{install_dir}/LICENSE-SeedSwap")
    write_manifest(bundle, version)
PY
    install -m 0644 "$nro" "$output/$release_name.nro"
    install -m 0644 "$standin" "$output/standin.nso"
    install -m 0644 "$zip" "$output"
    "$python" - "$project/tools" "$output/nx2-brerun-update.pyz" <<'PY'
from pathlib import Path
import sys
from zipfile import ZIP_DEFLATED, ZipFile

tools, output = map(Path, sys.argv[1:])
with ZipFile(output, "w", compression=ZIP_DEFLATED) as app:
    for module in ("release_manifest.py", "sd_update.py"):
        app.write(tools / module, module)
    app.writestr("__main__.py", "from sd_update import main\nmain()\n")
PY
    exit 0
fi
iza="$build/$name.iza"
node "$project/package.cjs" "$platform" "$nro" "$iza" "$build/verify" "$version"

cc -O2 -Wall -Wextra -DIZ_PREVIEW "${app_flags[@]}" -I"$build" -isystem "$stb" "$project/src/browser.c" "$project/src/archive_inventory.c" "$project/src/library_cache.c" \
    "$project/src/cover.c" "$project/src/settings.c" "$project/src/launch_error.c" \
    "$project/src/switch_archive.c" "$project/src/nup_parts.c" "$project/src/nup.c" "$project/src/nup_lz4b.c" \
    "$project/src/font_atlas.s" -Wa,-I"$build" -lzstd -lm -o "$build/preview"
preview_args=()
if [[ -n ${IZ2S_PREVIEW_COVERS:-} ]]; then
    preview_args=("$IZ2S_PREVIEW_COVERS/1.jpg" "$IZ2S_PREVIEW_COVERS/2.jpg" "$IZ2S_PREVIEW_COVERS/3.jpg")
fi
"$build/preview" "${preview_args[@]}" > "$build/preview.ppm"
"$python" - "$build/preview.ppm" "$build/preview.png" <<'PY'
from PIL import Image
import sys
with Image.open(sys.argv[1]) as preview:
    assert preview.size == (1920, 1080)
    preview.save(sys.argv[2])
PY

install -m 0644 "$nro" "$iza" "$build/preview.png" "$output"
install -m 0644 "$standin" "$output/standin.nso"
install -m 0644 "$brand" "$output/icon.jpg"
