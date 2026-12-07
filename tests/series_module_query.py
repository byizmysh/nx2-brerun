"""Check SDK module-query compatibility without changing real memory mappings."""
from pathlib import Path
import os
import subprocess
import tempfile
repo = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix="brerun-module-query-") as temporary:
    exe = Path(temporary) / "check"
    subprocess.run(["cc", "-std=gnu17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                    "-fno-omit-frame-pointer", "-no-pie", "-Isrc/runtime-upstream", "tests/module_query.c", "-o", exe],
                   cwd=repo, check=True)
    subprocess.run([exe], check=True,
                   env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0:halt_on_error=1", UBSAN_OPTIONS="halt_on_error=1"))
