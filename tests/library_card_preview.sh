#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"/..
out="$1"
mkdir -p "$out"
if ! test -s "$out/font.h"; then
    python3 font.py /usr/share/fonts/noto/NotoSans-Bold.ttf /usr/share/fonts/noto-cjk/NotoSansCJK-Bold.ttc \
        /usr/share/fonts/noto/NotoSans-Regular.ttf "$out/font.h" "$out/nx2-brerun-atlas.bin"
fi
printf '.section .rodata\n.globl iz_font\n.hidden iz_font\niz_font:\n.incbin "nx2-brerun-atlas.bin"\n.section .note.GNU-stack,"",%%progbits\n' > "$out/font.s"
version=$(sed -n 's/^version=//p' build.sh)
art=()
if [[ -n ${2:-} ]]; then
    art=(-DBR_PREVIEW_ART -isystem "${IZ2S_STB_INCLUDE:?Set the stb_image include directory}" src/cover.c src/folder_art.c)
fi
cc -std=gnu11 -O2 -ffunction-sections -fdata-sections -DIZ_PREVIEW -DSCENE_BRAND_RESULT \
    '-DIZ_NUP_TITLE="NX2 BreRun"' "-DIZ_NUP_VERSION=\"$version\"" -Isrc -I"$out" tests/library_card_preview.c "${art[@]}" \
    src/{settings,launch_error,switch_archive,archive_inventory,library_cache,library_cards,nup,nup_lz4b,nup_parts}.c \
    "$out/font.s" -Wa,-I"$out" -Wl,--gc-sections -lm -lzstd -o "$out/scene"
"$out/scene" > "$out/grid.ppm"
"$out/scene" recovery > "$out/recovery.ppm"
"$out/scene" recovery both > "$out/recovery-both.ppm"
if cmp -s "$out/recovery.ppm" "$out/recovery-both.ppm"; then exit 1;fi
echo "PASS both donor notices fit the available width"
"$out/scene" 0 7 > "$out/cards.ppm"
"$out/scene" 0 9 > "$out/missing.ppm"
"$out/scene" 1 4 > "$out/filters.ppm"
"$out/scene" 2 2 > "$out/groups.ppm"
"$out/scene" shelf 5 > "$out/collections.ppm"
python3 - "$out/collections.ppm" <<'PY'
from pathlib import Path
import sys
header,w,h,rgb=Path(sys.argv[1]).read_bytes().split(b'\n',3)
assert (header,w,h)==(b'P6',b'1920 1080',b'255')
for i in range(9):
    x=326+(i%3)*428+26
    y=233+(i//3)*200+24
    pixels={rgb[at:at+3] for j in range(48) for k in range(48) for at in [3*((y+j)*1920+x+k)]}
    assert len(pixels)>5, ('missing shelf icon',i)
PY
if [[ -n ${2:-} ]]; then
    "$out/scene" shelf 5 "$2" > "$out/collection-art.ppm"
fi
"$out/scene" layouts > "$out/default-layout.ppm"
"$out/scene" layouts list > "$out/favorites-layout.ppm"
for theme in 0 1 2 3; do
    "$out/scene" theme "$theme" > "$out/theme-$theme.ppm"
    "$out/scene" theme "$theme" warm | cmp - "$out/theme-$theme.ppm"
    "$out/scene" theme "$theme" settings > "$out/theme-$theme-settings.ppm"
    "$out/scene" theme "$theme" list > "$out/theme-$theme-list.ppm"
    if (( theme )); then
        for scene in "" -settings -list;do
            if cmp -s "$out/theme-$theme$scene.ppm" "$out/theme-0$scene.ppm";then exit 1;fi
        done
    fi
done
cmp "$out/grid.ppm" "$out/theme-0.ppm"
"$out/scene" theme 255 | cmp - "$out/grid.ppm"
echo "PASS live menu, grid, list, cached tiles and unknown theme"

for index in 0 1 5 12 15 16; do
    BR_CHECK_DOCK=1 "$out/scene" gallery "$index"
done
echo "PASS Gallery dock stable across artwork and detail changes on two pages"

for view in gallery focus; do
    BR_CHECK_BAKED=1 "$out/scene" "$view" 0
done
echo "PASS warm and cold Gallery/Focus pixels match across themes, cover updates and page changes"
