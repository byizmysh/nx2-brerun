"""Block the display while the controller loop continues, then release it."""
from pathlib import Path
import subprocess
import tempfile

root=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as work:
    binary=Path(work)/'frame'
    subprocess.run(['cc','-std=c17','-O2','-Wall','-Wextra','-Werror','-pthread','-Isrc',
                    '-DIZ_BRERUN_TEST_INSTALL','tests/frame_present.c','-o',binary],cwd=root,check=True)
    subprocess.run([binary],check=True,timeout=10)
    subprocess.run(['cc','-std=c17','-O2','-Wall','-Wextra','-Werror','-Isrc',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all','-no-pie',
                    'tests/gallery_compact.c','-o',binary],cwd=root,check=True)
    subprocess.run([binary],check=True,timeout=10)
    subprocess.run(['cc','-std=c17','-O2','-Wall','-Wextra','-Werror','-Isrc',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all','-no-pie',
                    'tests/library_display.c','-o',binary],cwd=root,check=True)
    subprocess.run([binary],check=True,timeout=10)
