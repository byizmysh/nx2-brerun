"""Check the real local compatibility journal with a disposable SD layout."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix="brerun-play-tests-") as work:
    exe = Path(work) / "check"
    subprocess.run(["cc", "-std=gnu17", "-Wall", "-Wextra", "-Werror", "-fdata-sections", "-ffunction-sections",
                    "-no-pie", "-fsanitize=address,undefined", "-Isrc", "tests/play_tests.c", "src/settings.c",
                    "src/diagnostic_log.c", "-Wl,--gc-sections,--wrap=fsync,--wrap=fopen", "-o", exe], cwd=repo, check=True)
    subprocess.run([exe], cwd=work, check=True)
