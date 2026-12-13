#!/usr/bin/env python3
"""Check external-image paths and host identity. Optionally verify upstream release ZIPs."""
from hashlib import sha256
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[1]
REFERENCES = {
    "4e7203ba42b0c4e3e03c02daf317cc53cca9172725c2d87538c6a47bb42bf584",
    "8be619b6051520d9d97079581ca97e6dc09743749ca696ff3e22038cb912358a",
    "a3e4a70e9debcad0a9c6c8758573b7f7fcd089dd6383b7941d52eb87c856e7fd",
}


def main():
    with tempfile.TemporaryDirectory() as name:
        tmp = Path(name)
        binary = tmp / "check"
        subprocess.run(["cc", "-std=gnu11", "-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                        "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections", "-Wl,--wrap=iz_external_image_check",
                        "-no-pie", "-I", ROOT / "src", ROOT / "tests/external_image.c", ROOT / "src/external_source.c",
                        ROOT / "src/pc_reader.c", ROOT / "src/layered/romfs_paths.c", ROOT / "src/layered/external_host.c",
                        ROOT / "src/layered/external_image.c", "-lcrypto", "-o", binary], check=True)

        def check(mode):
            subprocess.run([binary, mode], cwd=tmp, check=True, timeout=15,
                           env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0:halt_on_error=1"})

        hen = tmp / "sdmc:/kaihen/bin/hen/main"
        ro = tmp / "sdmc:/kaihen/bin/ro/main"
        hen.parent.mkdir(parents=True)
        ro.parent.mkdir(parents=True)
        check("unknown")
        ro.write_bytes(bytes(44373))
        hen.write_bytes(bytes(276772))
        check("unknown")
        runtime = os.environ.get("BRERUN_IZ2S_FAST7_PACKAGE")
        if runtime:
            core = tmp / "sdmc:/iz2s/core/bin/core/main"
            iz2s_ro = tmp / "sdmc:/iz2s/core/bin/ro/main"
            core.parent.mkdir(parents=True)
            iz2s_ro.parent.mkdir(parents=True)
            core.write_bytes((Path(runtime) / "core/main").read_bytes())
            expected_ro = (Path(runtime) / "ro/main").read_bytes()
            iz2s_ro.write_bytes(expected_ro)
            check("fast7")
            iz2s_ro.write_bytes(bytes([expected_ro[0] ^ 255]) + expected_ro[1:])
            check("unknown")
            iz2s_ro.write_bytes(expected_ro)
        seen_ro = set()
        for arg in sys.argv[1:]:
            path = Path(arg)
            assert sha256(path.read_bytes()).hexdigest() in REFERENCES
            with ZipFile(path) as archive:
                hen.write_bytes(archive.read("sdcard/kaihen/bin/hen/main"))
                expected_ro = archive.read("sdcard/kaihen/bin/ro/main")
                ro.write_bytes(expected_ro)
            # Stock IZ2S files may coexist with a separately bootable kaiHEN.
            check("known")
            for other_ro in seen_ro - {expected_ro}:
                ro.write_bytes(other_ro)
                check("fast7" if runtime else "unknown")
            ro.write_bytes(expected_ro)
            seen_ro.add(expected_ro)
            with ro.open("r+b") as output:
                output.seek(100)
                old = output.read(1)[0]
                output.seek(100)
                output.write(bytes([old ^ 255]))
            check("fast7" if runtime else "unknown")
        print(f"PASS: external image paths, split handling, overlays, endpoints, unknown host, {len(sys.argv)-1} reference pairs")


if __name__ == "__main__":
    main()
