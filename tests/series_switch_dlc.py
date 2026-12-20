"""Use the production selector, metadata checks, writer and launch catalog with a synthetic decoded DLC."""
from pathlib import Path
import os, shutil, subprocess, tempfile
repo=Path(__file__).resolve().parents[1]
source=Path(os.environ.get("IZ_SWITCH1_SOURCE",repo.parent/"nx-brerun-baseline-0.1.92/candidate-r129/source"))
with tempfile.TemporaryDirectory() as name:
    work=Path(name)
    for leaf in ["src/nsz_import.c","src/nsz_import.h","src/nsz_cache.c","vendor/seedswap-dump/pkg.c",
                 "vendor/seedswap-dump/pkg.h","vendor/seedswap-dump/dump_sections.c"]:
        target=work/leaf
        target.parent.mkdir(parents=True,exist_ok=True)
        shutil.copyfile(source/leaf,target)
    shutil.copyfile(repo/'src/switch1/archive_preview.h',work/'src/iz_switch_archive_preview.h')
    subprocess.run(['patch','--batch','-p1','-i',repo/'src/switch1/archive-import.patch'],cwd=work,check=True,stdout=subprocess.DEVNULL)
    pkg=work/'vendor/seedswap-dump/pkg.c'
    methods=pkg.read_text()
    (work/'meta.c').write_text('#include "pkg.h"\n#include <string.h>\n#include <stdio.h>\n'+methods[methods.index('static bool ends_with('):methods.index('\n}',methods.index('static bool ends_with('))+2]+'\n'+methods[methods.index('const PkgMeta *pkg_meta('):methods.index('int pkg_programs(')])
    subprocess.run(['cc','-std=gnu11','-O1','-g','-fno-omit-frame-pointer','-fsanitize=address,undefined',
                    '-no-pie','-Wall','-Wextra','-Werror','-DIZ_HAS_SWITCH1','-ffunction-sections','-fdata-sections',
                    '-Isrc','-I'+str(work/'src'),'-I'+str(work/'vendor/seedswap-dump'),'-I'+str(source/'vendor/seedswap-dump'),
                    'tests/switch_dlc.c',work/'meta.c','src/layered/switch_dlc.c','src/switch_archive.c',
                    'src/nup.c','src/nup_parts.c','-Wl,--gc-sections','-o',work/'test'],cwd=repo,check=True)
    subprocess.run([work/'test'],cwd=work,check=True)
