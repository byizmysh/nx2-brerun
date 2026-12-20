#!/usr/bin/env bash
set -euo pipefail
out=$(realpath -m "${1:?provide an output directory}")
atlas=""
if (( $#>1 )); then atlas=$(realpath "$2"); fi
cd "$(dirname "$0")"
sdk="${DEVKITPRO:-$HOME/.local/opt/nx2-relink-0.1.12/devkitpro}"
export DEVKITPRO="$sdk" DEVKITA64="$sdk/devkitA64"
mkdir -p "$out"
tmp=$(mktemp -d "$out/.lab.XXXXXXXX")
trap 'rm -rf -- "$tmp"' EXIT
# Reuse the normal overlay painter and NRO validation without the game SDK.
sed '/^static BrStats br_stats(/,$d' ../../src/direct_hud_draw.inc > "$tmp/paint.inc"
sed '/^static const char iz2s_launcher/,$d' ../../src/launcher_return.inc > "$tmp/check_nro.inc"
grep -q 'static void br_caption' "$tmp/paint.inc"
grep -q 'static bool launcher_nro' "$tmp/check_nro.inc"
if [[ -n $atlas ]]; then
    cp "$atlas"/{font.h,nx2-brerun-atlas.bin} "$tmp/"
else
    python3 ../../font.py /usr/share/fonts/noto/NotoSans-Bold.ttf /usr/share/fonts/noto-cjk/NotoSansCJK-Bold.ttc \
        /usr/share/fonts/noto/NotoSans-Regular.ttf "$tmp/font.h" "$tmp/nx2-brerun-atlas.bin"
fi
sed '/^    .section .rodata.iz_brand/,$d' ../../src/font_atlas.s > "$tmp/font.s"
cc="$sdk/devkitA64/bin/aarch64-none-elf-gcc"
"$cc" -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE -O2 -Wall -Wextra -Werror \
    -ffunction-sections -fdata-sections -D__SWITCH__ -D__SWITCH2__ -isystem "$sdk/libounce/include" \
    -I../../src -I"$tmp" -Wa,-I"$tmp" -specs="$sdk/libounce/switch.specs" lab.c "$tmp/font.s" \
    -L"$sdk/libounce/lib" -Wl,--gc-sections -lnx -o "$tmp/lab.elf"
"$sdk/tools/bin/nacptool" --create 'BreRun Return Test' 'IZMYSH' '0.1.1-exp' "$tmp/lab.nacp"
"$sdk/tools/bin/elf2nro" "$tmp/lab.elf" "$tmp/return.nro" --nacp="$tmp/lab.nacp" --icon="$sdk/libounce/default_icon.jpg"
python3 - "$tmp/return.nro" <<'PYTHON'
from pathlib import Path
from struct import unpack_from
import sys
nro=Path(sys.argv[1]).read_bytes()
assert nro[16:20]==b'NRO0'
end=unpack_from('<I',nro,24)[0]
assert nro[end:end+4]==b'ASET'
off,size=unpack_from('<QQ',nro,end+24)
assert size>=0x3070 and end+off+size<=len(nro)
assert nro[end+off:end+off+512].split(b'\0')[0]==b'BreRun Return Test'
assert b'Return to BreRun' in nro and b'sdmc:/switch/nx2-brerun/nx2-brerun.nro' in nro
PYTHON
mv "$tmp/return.nro" "$out/brerun-return-test.nro"
sha256sum "$out/brerun-return-test.nro"
