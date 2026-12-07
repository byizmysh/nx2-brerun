#!/usr/bin/env python3
"""Exercise the production read-only USB filesystem and SCSI layers on real images."""
import hashlib
import os
import shutil
import pathlib
import struct
import subprocess
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
USB = ROOT / "src/usb"
HOST = ROOT / "tests/usb_host"
FATFS = [USB / "fatfs/ff.c", USB / "fatfs/ffunicode.c"]


def run(*args, **kwargs):
    subprocess.run(args, check=True, timeout=90, env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0:halt_on_error=1"}, **kwargs)


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").digest()


def partitioned(target, volume, gpt):
    start = 64
    header = bytearray(start * 512)
    header[510:512] = b"\x55\xaa"
    header[450] = 0xee if gpt else 0x0c
    struct.pack_into("<II", header, 454, 1 if gpt else start, volume.stat().st_size // 512)
    if gpt:
        header[512:520] = b"EFI PART"
        struct.pack_into("<QII", header, 512 + 72, 2, 128, 128)
        header[1024:1040] = bytes.fromhex("a2a0d0ebe5b9334487c068b6b72699c7")
        struct.pack_into("<QQ", header, 1024 + 32, start, start + volume.stat().st_size // 512 - 1)
    with target.open("wb") as disk, volume.open("rb") as src:
        disk.write(header)
        shutil.copyfileobj(src, disk)


def main():
    with tempfile.TemporaryDirectory() as tmp:
        tmp = pathlib.Path(tmp)
        cfg = (USB / "ffconf.h").read_text().replace("FF_FS_READONLY\t1", "FF_FS_READONLY\t0")
        (tmp / "writer.h").write_text(cfg)
        flags = ["-std=gnu11", "-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                 "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections", "-fno-pie", "-no-pie",
                 "-I", ROOT / "src", "-I", USB, "-I", HOST]
        run("cc", *flags, "-DCREATE_FIXTURE", "-include", tmp / "writer.h", HOST / "volume.c",
            *FATFS, "-o", tmp / "writer")
        run("cc", *flags, "-pthread", HOST / "volume.c", ROOT / "src/usb_source.c", ROOT / "src/external_source.c",
            USB / "usbms.c", ROOT / "src/nup.c", ROOT / "src/virtual_romfs.c", *FATFS, "-lzstd", "-o", tmp / "reader")
        for fmt, command in [("FAT32", ["mkfs.fat", "-F", "32"]), ("exFAT", ["mkfs.exfat"])]:
            volume = tmp / fmt
            with volume.open("wb") as file:
                file.truncate(64 * 1024 * 1024)
            run(*command, volume, stdout=subprocess.DEVNULL)
            run(tmp / "writer", volume)
            for layout in ("volume", "MBR", "GPT"):
                path = volume if layout == "volume" else tmp / layout
                if path != volume:
                    partitioned(path, volume, layout == "GPT")
                before = digest(path)
                run(tmp / "reader", path)
                assert digest(path) == before
                print(f"{fmt} {layout}: listing, nested read, EOF, cancellation, SCSI errors, reconnect, SHA-256 OK")


if __name__ == "__main__":
    main()
