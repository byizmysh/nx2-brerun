"""Run external browse and preparation with an in-memory device and real on-disk cache."""
import os
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
for test_install in (False, True):
    with tempfile.TemporaryDirectory(prefix="brerun-external-backend-") as directory:
        work = Path(directory)
        exe = work / "backend-test"
        flags = ["-DIZ_BRERUN_TEST_INSTALL"] if test_install else []
        subprocess.run(["cc", "-std=gnu11", "-O1", "-g", "-fno-omit-frame-pointer",
                        "-fsanitize=address,undefined", "-no-pie", "-Wall", "-Wextra", "-Werror",
                        "-ffunction-sections", "-fdata-sections", "-Isrc", *flags,
                        "tests/external_backend_host.c", "src/external_browser_backend.c",
                        "src/external_source.c", "src/external_cache.c", "src/virtual_romfs.c", "src/nup.c",
                        "-Wl,--gc-sections,--wrap=fread", "-lcrypto", "-lzstd", "-o", exe], cwd=repo, check=True)
        subprocess.run([exe], cwd=work, check=True,
                       env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0:halt_on_error=1",
                            "UBSAN_OPTIONS": "halt_on_error=1"})
