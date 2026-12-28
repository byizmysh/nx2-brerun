# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as work:
    (Path(work) / "switch.h").touch()  # Mock USB service in br_mtp_usb.c
    for module in ("br_mtp", "br_mtp_usb", "usb_hint"):
        test = Path(work) / module
        subprocess.run(["cc", "-std=gnu11", "-Og", "-Wall", "-Wextra", "-Werror",
                        "-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-no-pie",
                        "-I", work, root / f"tests/{module}.c", "-o", test], check=True)
        subprocess.run([test], check=True, cwd=work)
