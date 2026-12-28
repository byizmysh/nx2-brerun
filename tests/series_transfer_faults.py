"""Replay interrupted socket calls and storage failures on disposable transfers."""
from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix="brerun-transfer-faults-") as tmp:
    exe = Path(tmp) / "faults"
    subprocess.run(["cc", "-std=gnu11", "-O1", "-g", "-ffunction-sections", "-fdata-sections", "-Isrc",
                    "-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-no-pie", "-Wl,--gc-sections",
                    "-Wl,--wrap=malloc,--wrap=recv,--wrap=read,--wrap=close,--wrap=readdir,--wrap=fsync,--wrap=write",
                    "tests/transfer_faults.c", "src/switch_archive.c", "src/nup_parts.c",
                    "src/nup.c", "src/nup_lz4b.c", "-lzstd", "-lz", "-o", exe], cwd=root, check=True)
    subprocess.run([exe], cwd=tmp, check=True, timeout=15,
                   env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0:halt_on_error=1", UBSAN_OPTIONS="halt_on_error=1"))
