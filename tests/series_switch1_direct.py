"""Run the actual Direct storage adapter against an isolated card."""
from pathlib import Path
import subprocess
import tempfile
repo = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'bridge'
    mods=Path(tmp)/'modsets.o'
    subprocess.run(['c++','-std=c++20','-fsanitize=address,undefined','-Isrc','-ffunction-sections',
                    '-fdata-sections','-c','src/layered/modsets.cpp','-o',mods],cwd=repo,check=True)
    subprocess.run(['cc','-Wall','-Wextra','-Werror','-Isrc','-ffunction-sections',
                    '-fsanitize=address,undefined','tests/switch1_direct_storage.c','src/settings.c','src/nup_parts.c','src/nup.c',
                    'src/switch1/direct_storage.c',mods,'-lstdc++','-Wl,--gc-sections','-o',exe],cwd=repo,check=True)
    subprocess.run([exe],cwd=tmp,check=True)
