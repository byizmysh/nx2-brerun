#!/usr/bin/env bash
set -euo pipefail
project=$(cd "$(dirname "$0")" && pwd)
sdk=${DEVKITPRO:-"$HOME/.local/opt/nx2-relink-0.1.12/devkitpro"}
export DEVKITPRO="$sdk" DEVKITA64="$sdk/devkitA64"
output=${1:-"$project/dist"}
mkdir -p "$output"
output=$(cd "$output" && pwd)
build=$(mktemp -d "$output/.lab.XXXXXXXX")
trap 'rm -rf -- "$build"' EXIT
arch=(-march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE)
flags=(-O2 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -D__SWITCH__ -D__SWITCH2__ -isystem "$sdk/libounce/include")
cc="$sdk/devkitA64/bin/aarch64-none-elf-gcc"
cxx="$sdk/devkitA64/bin/aarch64-none-elf-g++"
"$cc" "${arch[@]}" "${flags[@]}" -c "$project/main.c" -o "$build/main.o"
"$cxx" "${arch[@]}" "${flags[@]}" -std=gnu++20 -fno-exceptions -fno-rtti -c "$project/group.cpp" -o "$build/group.o"
"$cxx" "${arch[@]}" -specs="$sdk/libounce/switch.specs" "$build/main.o" "$build/group.o" -L"$sdk/libounce/lib" -Wl,--gc-sections -lnx -o "$build/lab.elf"
label=brerun-profile-lab
"$sdk/tools/bin/nacptool" --create 'BreRun Profile Lab' 'NX2 BreRun' '0.1.0-exp' "$build/lab.nacp"
"$sdk/tools/bin/elf2nro" "$build/lab.elf" "$build/$label.nro" --nacp="$build/lab.nacp" --icon="$sdk/libounce/default_icon.jpg"
python3 - "$build" "$output" "$project" "$label" <<'PY'
import os
from pathlib import Path
import sys
import struct
import zipfile
build, out, project=map(Path,sys.argv[1:4]); name=sys.argv[4]
nro=(build/(name+'.nro')).read_bytes()
assert nro[16:20]==b'NRO0'
end=struct.unpack_from('<I',nro,24)[0]
assert nro[end:end+4]==b'ASET'
off,size=struct.unpack_from('<QQ',nro,end+24)
assert size>=0x3070 and end+off+size<=len(nro)
assert nro[end+off+0x3060:end+off+0x3070].split(b'\0')[0]==b'0.1.0-exp'
zipfile_path=build/(name+'-experimental.zip')
with zipfile.ZipFile(zipfile_path,'w',zipfile.ZIP_DEFLATED) as z:
    for folder in ('switch/'+name,'iz2s/modules/'+name):
        z.writestr(folder+'/'+name+'.nro',nro)
        if folder.startswith('iz2s/'):z.writestr(folder+'/launcher.nro',nro)
        for doc in ('README.md','README.ru.md'):z.write(project/doc,folder+'/'+doc)
        z.write(project.parents[1]/'LICENSE',folder+'/LICENSE')
with zipfile.ZipFile(zipfile_path) as z: assert z.testzip() is None
os.replace(zipfile_path,out/zipfile_path.name)
os.replace(build/(name+'.nro'),out/(name+'.nro'))
PY
