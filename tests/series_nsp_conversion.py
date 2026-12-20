"""Exercise the production PFS writer and split-file reader with synthetic content."""
from pathlib import Path
import tempfile
import subprocess

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as d:
    exe = Path(d)/'nsp'
    subprocess.run(['cc','-g','-O1','-Wall','-Wextra','-Werror','-Isrc','-ffunction-sections',
                    '-fsanitize=address,undefined','-DIZ_DIRECT_ENGINE','-DBR_NSP_LIMIT=512','-DBR_NSP_PART=256',
                    'tests/nsp_conversion.c','src/nsp_convert.c','src/switch_archive.c','src/nup_parts.c',
                    'src/nup.c','-Wl,--gc-sections','-lzstd','-lcrypto','-o',exe],check=True,cwd=root)
    subprocess.run([exe],cwd=d,check=True)
print('NSP capacity, checksum, readback, cancel, keep, combined and update-only NSZ deletion, split parts and changed files passed.')
