"""Check large Join preflight and write failure with mocked sizes, no huge files."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix="brerun-large-join-") as temporary:
    binary = Path(temporary) / "large-join"
    subprocess.run([
        "cc", "-std=gnu11", "-D_GNU_SOURCE", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
        "-ffunction-sections", "-fdata-sections", "-Isrc", "tests/sd_parts_large_host.c",
        "src/sd_parts.c", "src/switch_archive.c", "src/nup_parts.c", "src/nup.c", "src/nup_lz4b.c",
        "-Wl,--gc-sections", "-Wl,--wrap=iz_sd_open_parts,--wrap=iz_archive_close,--wrap=iz_archive_size",
        "-Wl,--wrap=statvfs,--wrap=fwrite", "-lcrypto", "-lzstd", "-llz4", "-o", str(binary),
    ], check=True, cwd=root)
    subprocess.run([binary], check=True, cwd=root)
