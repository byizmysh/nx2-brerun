"""Exercise the production USB dump importer with checked reads and real SD-side files."""
import os
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
upstream = Path(os.environ.get("NX2_RELINK_SOURCE", Path.home() / ".local/opt/nx2-relink-0.1.12"))
with tempfile.TemporaryDirectory(prefix="brerun-usb-import-") as directory:
    work = Path(directory)
    nup = work / "fixture.nup"
    subprocess.run([upstream / ".venv/bin/python", repo / "tests/fixture.py", nup], cwd=repo, check=True)
    subprocess.run(["cc", "-std=gnu17", "-Wall", "-Wextra", "-Werror", "-fno-omit-frame-pointer", "-no-pie",
                    "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-ffunction-sections",
                    "-fdata-sections", "-Wl,--gc-sections", "-Isrc", "tests/usb_import.c", "src/usb_import.c",
                    "src/external_source.c", "src/nup_parts.c", "src/switch_archive.c", "src/nup.c", "src/nup_lz4b.c", "src/virtual_romfs.c",
                    "-lcrypto", "-lzstd", "-o", work / "check"], cwd=repo, check=True)
    subprocess.run([work / "check", nup], cwd=work, check=True, timeout=30)
    assert not list((work / "Games").rglob(".usb-copy-*"))
