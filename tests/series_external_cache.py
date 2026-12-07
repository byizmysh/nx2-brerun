"""Run cache I/O against the production inventory, NPDM parser, and SHA-256 code."""
from pathlib import Path
import subprocess,os,tempfile
repo=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='brerun-ext-cache-') as name:
    work=Path(name); exe=work/'cache-test'
    subprocess.run(['cc','-std=gnu11','-O1','-g','-fno-omit-frame-pointer','-fsanitize=address,undefined',
                    '-no-pie','-Wall','-Wextra','-Werror','-ffunction-sections','-fdata-sections','-Isrc',
                    'tests/external_cache_host.c','src/external_cache.c','src/external_source.c','src/nup.c',
                    '-Wl,--gc-sections,--wrap=fwrite,--wrap=fsync','-lcrypto','-lzstd','-o',exe],cwd=repo,check=True)
    subprocess.run([exe],cwd=work,check=True,env={**os.environ,'ASAN_OPTIONS':'detect_leaks=0:halt_on_error=1','UBSAN_OPTIONS':'halt_on_error=1'})
