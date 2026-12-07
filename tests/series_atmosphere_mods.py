"""Exercise automatic Atmosphere resources using the production mod selection."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='brerun-atmosphere-') as name:
    root = Path(name)
    flags = shlex.split(os.environ.get('CFLAGS', ''))
    subprocess.run(['cc', '-std=gnu11', *flags, '-ffunction-sections', '-fdata-sections', '-Isrc',
                    '-c', 'src/settings.c', '-o', root/'settings.o'], cwd=repo, check=True)
    subprocess.run(['g++', '-std=c++17', *flags, '-Wall', '-Wextra', '-Werror', '-ffunction-sections',
                    '-fdata-sections', '-Isrc', 'tests/atmosphere_mods.cpp', 'src/layered/modsets.cpp',
                    'src/layered/modimport.cpp', root/'settings.o', '-lminizip','-larchive', '-lz',
                    '-Wl,--gc-sections,--wrap=fsync,--wrap=rename', '-o', root/'test'], cwd=repo, check=True)
    subprocess.run([root/'test'], cwd=root, check=True)
