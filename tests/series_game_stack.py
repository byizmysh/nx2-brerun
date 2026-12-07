"""Check real stack policy under ASan/UBSan and compile its AArch64 entry."""
from pathlib import Path
import os
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
upstream = Path(os.environ.get("NX2_RELINK_SOURCE", Path.home() / ".local/opt/nx2-relink-0.1.12"))
with tempfile.TemporaryDirectory(prefix="brerun-stack-") as temporary:
    work = Path(temporary)
    subprocess.run(["cc", "-std=gnu17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                    "-fno-omit-frame-pointer", "-no-pie", "-Isrc", "-Isrc/runtime-upstream",
                    "-ffunction-sections", "-fdata-sections", "tests/game_stack.c", "src/nup.c", "src/nup_lz4b.c",
                    "-lzstd", "-Wl,--gc-sections", "-o", work / "check"], cwd=repo, check=True)
    subprocess.run([work / "check"], check=True,
                   env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0:halt_on_error=1", UBSAN_OPTIONS="halt_on_error=1"))
    sdk = Path(os.environ.get("DEVKITPRO", upstream / "devkitpro"))
    subprocess.run([sdk / "devkitA64/bin/aarch64-none-elf-gcc", "-c", repo / "src/game_stack.s",
                    "-o", work / "entry.o"], check=True)
