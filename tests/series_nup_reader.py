"""Run the existing NUP reader and split metadata checks under sanitizers."""
from pathlib import Path
import os
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
upstream = Path(os.environ.get("NX2_RELINK_SOURCE", Path.home() / ".local/opt/nx2-relink-0.1.12"))
with tempfile.TemporaryDirectory(prefix="brerun-nup-reader-") as temporary:
    work = Path(temporary)
    subprocess.run(["python3", repo / "adapt_runtime.py", upstream, work / "runtime"], check=True)
    subprocess.run([upstream / ".venv/bin/python", repo / "tests/fixture.py", work / "fixture.nup"], check=True)
    subprocess.run(["cc", "-std=gnu17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                    "-fno-omit-frame-pointer", "-no-pie", "-Isrc", "-I" + str(work / "runtime"),
                    "-ffunction-sections", "-fdata-sections", "tests/check.c", "src/nso.c", "src/nup.c",
                    "src/nup_parts.c", "src/nup_lz4b.c", "src/zbic.c", "src/virtual_romfs.c", "src/game_memory.c",
                    "src/settings.c", "src/launch_error.c", "-lzstd", "-lcrypto", "-Wl,--gc-sections", "-o", work / "check"],
                   cwd=repo, check=True)
    subprocess.run([work / "check", work / "fixture.nup", "fixture"], check=True, cwd=work,
                   env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0:halt_on_error=1", UBSAN_OPTIONS="halt_on_error=1"))
