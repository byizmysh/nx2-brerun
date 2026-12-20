"""Host tests for the loader's short CPU boost and Direct settings."""
from pathlib import Path
import tempfile
import subprocess
repo = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as work:
    exe = Path(work)/'perf'
    subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-O1','-Isrc','-fsanitize=address,undefined','-no-pie','-fno-sanitize-recover=all',
                    'tests/direct_performance.c','-o',exe],check=True,cwd=repo)
    subprocess.run([exe],check=True)
