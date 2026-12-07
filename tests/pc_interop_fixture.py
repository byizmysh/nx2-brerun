"""Shared on-disk fixture and production NXN1 client for host interoperability checks."""
import os
from pathlib import Path
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[1]
TITLE = 0x0400000000001000


def prepare_game(share):
    game = share / "set/prepared"
    (game / "exefs").mkdir(parents=True)
    metadata = bytearray(192)
    metadata[:4] = b"META"
    metadata[12] = 1
    struct.pack_into("<II", metadata, 0x70, 128, 64)
    metadata[128:132] = b"ACI0"
    struct.pack_into("<Q", metadata, 144, TITLE)
    (game / "exefs/main.npdm").write_bytes(metadata)
    (game / "exefs/main").write_bytes(bytes(i % 251 for i in range(500111)))
    (game / "info.txt").write_bytes(b"test game\n")
    image = game / "romfs.bin"
    image.mkdir()
    first_part = bytearray(b"a" * 500)
    first_part[:80] = bytes(80)
    for position in (0, 8, 24, 40, 56, 72):
        struct.pack_into("<Q", first_part, position, 80)
    (image / "00").write_bytes(first_part)
    (image / "01").write_bytes(b"b" * 500)
    return game


def build_client(work):
    binary = work / "interop"
    subprocess.run([
        "cc", "-std=gnu11", "-O1", "-g", "-fno-omit-frame-pointer", "-fsanitize=address,undefined",
        "-no-pie", "-Wall", "-Wextra", "-Werror", "-ffunction-sections", "-fdata-sections", "-Isrc",
        "tests/external_pc_interop.c", "src/external_pc.c", "src/pc_reader.c", "src/external_cache.c",
        "src/external_source.c", "src/nup.c", "src/virtual_romfs.c",
        "-Wl,--gc-sections,--wrap=connect", "-lcrypto", "-lzstd", "-o", binary,
    ], cwd=ROOT, check=True)
    return binary


def verify_game(client, port, cache, game):
    output = subprocess.check_output(
        [client, f"192.168.2.7:{port}", cache], text=True, timeout=15,
        env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0:halt_on_error=1", "UBSAN_OPTIONS": "halt_on_error=1"},
    )
    cached = Path(output.strip())
    assert cached.parent == cache / f"{TITLE:016x}"
    assert not (cached / "romfs.bin").exists()
    for leaf in ("exefs/main", "exefs/main.npdm", "info.txt"):
        assert (cached / leaf).read_bytes() == (game / leaf).read_bytes()
    return cached
