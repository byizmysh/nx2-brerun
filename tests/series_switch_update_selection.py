"""Exercise the archive selector and the actual adapted Switch 1 cache code."""
from pathlib import Path
import os
import shutil, subprocess, tempfile
repo=Path(__file__).resolve().parents[1]
source = Path(os.environ.get("IZ_SWITCH1_SOURCE", repo.parent / "nx-brerun-baseline-0.1.92/candidate-r129/source"))
with tempfile.TemporaryDirectory(prefix='brerun-update-selection-') as name:
    work=Path(name); snapshot=work/'r129'
    for leaf in ['src/nsz_import.c','src/nsz_import.h','src/nsz_cache.c','vendor/seedswap-dump/dump_sections.c',
                 'vendor/seedswap-dump/pkg.h','vendor/seedswap-dump/pkg.c','vendor/seedswap-dump/dump_sections.h']:
        dst=snapshot/leaf; dst.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(source/leaf,dst)
    for leaf in ['switch_archive.h','switch_archive_internal.h']:
        shutil.copyfile(repo/'src'/leaf,snapshot/'src'/leaf)
    shutil.copyfile(repo/'src/switch1/archive_preview.h',snapshot/'src/iz_switch_archive_preview.h')
    subprocess.run(['patch','--batch','-p1','-i',str(repo/'src/switch1/archive-import.patch')],cwd=snapshot,check=True,stdout=subprocess.DEVNULL)
    binary=work/'test'
    subprocess.run(['cc','-std=gnu11','-O2','-DSEEDSWAP_OPENSSL','-Wall','-Wextra','-ffunction-sections','-fdata-sections',
        '-I'+str(snapshot/'src'),'-I'+str(snapshot/'vendor/seedswap-dump'),'-I'+str(source/'vendor/seedswap-dump'),'-Isrc',
        'tests/switch_update_selection.c',snapshot/'src/nsz_cache.c',snapshot/'src/nsz_import.c',
        source/'vendor/seedswap-dump/crypto.c',source/'vendor/seedswap-dump/compat/nsofile.c','src/switch_archive.c','src/nup.c','src/nup_parts.c',
        '-Wl,--gc-sections,--wrap=fsync,--wrap=rename','-lcrypto','-lzstd','-llz4','-o',binary],cwd=repo,check=True)
    subprocess.run([binary],cwd=work,check=True)
    subprocess.run(['cc','-std=gnu11','-O1','-DSEEDSWAP_OPENSSL','-Wall','-Wextra','-ffunction-sections','-fdata-sections',
        '-no-pie','-fsanitize=address,undefined','-fno-sanitize-recover=all',
        '-I'+str(snapshot/'src'),'-I'+str(snapshot/'vendor/seedswap-dump'),'-I'+str(source/'vendor/seedswap-dump'),'-Isrc',
        'tests/switch_import_parts.c','-Wl,--gc-sections','-o',binary],cwd=repo,check=True)
    subprocess.run([binary],cwd=work,check=True)
