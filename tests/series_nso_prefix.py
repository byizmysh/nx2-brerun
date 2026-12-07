"""Compile the actual NSO decoder, with deterministic allocation failures."""
from pathlib import Path
import os
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
upstream = Path(os.environ.get("NX2_RELINK_SOURCE", Path.home() / ".local/opt/nx2-relink-0.1.12"))
with tempfile.TemporaryDirectory(prefix="brerun-nso-prefix-") as temporary:
    work = Path(temporary)
    subprocess.run(["python3", repo / "adapt_runtime.py", upstream, work / "runtime"], check=True)
    subprocess.run(["cc", "-std=gnu17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                    "-fno-omit-frame-pointer", "-no-pie", "-Isrc", "-I" + str(work / "runtime"),
                    "-ffunction-sections", "-fdata-sections", "tests/nso_prefix.c", "src/nso.c",
                    "src/nup.c", "src/nup_lz4b.c", "src/zbic.c", "-lzstd",
                    "-Wl,--gc-sections,--wrap=malloc,--wrap=aligned_alloc,--wrap=free", "-o", work / "check"],
                   cwd=repo, check=True)
    subprocess.run([work / "check"], check=True,
                   env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0:halt_on_error=1", UBSAN_OPTIONS="halt_on_error=1"))
