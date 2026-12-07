"""Compile the production archive reader and exercise numbered on-card parts."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix="brerun-mixed-parts-") as temporary:
    binary = Path(temporary) / "archive-parts"
    subprocess.run([
        "cc", "-std=gnu11", "-D_DEFAULT_SOURCE", "-Wall", "-Wextra", "-Werror",
        "-ffunction-sections", "-fdata-sections",
        "-Wl,--gc-sections", "-Isrc", "tests/archive_parts_mixed.c",
        "src/switch_archive.c", "src/nup_parts.c", "src/nup.c", "-o", str(binary),
    ], check=True, cwd=root)
    subprocess.run([str(binary)], check=True, cwd=root)
