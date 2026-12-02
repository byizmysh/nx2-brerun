#!/usr/bin/env python3
"""Check the shipped upstream blob, config layout and archived source fidelity.

These are static packaging checks, not a console save/restore test.
"""
import hashlib
import importlib.util
import json
from pathlib import Path
import struct
import sys
import tempfile

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[1]
STANDIN = ROOT / "standin"
spec = importlib.util.spec_from_file_location("verify_standin", STANDIN / "verify_blob.py")
verifier = importlib.util.module_from_spec(spec)
spec.loader.exec_module(verifier)
module = Path(sys.argv[1]) if len(sys.argv) > 1 else STANDIN / "standin.nso"
data = verifier.verify(module)
assert data == verifier.verify(STANDIN / "standin.nso")
metadata = json.loads((STANDIN / "upstream.json").read_text())
assert metadata["release"] == "v0.6.4"
assert metadata["binary"]["sha256"] == verifier.EXPECTED_SHA256
assert metadata["binary"]["bytes"] == verifier.EXPECTED_SIZE
assert metadata["binary"]["release_matches_tag_bytes"]
assert metadata["binary"]["same_as_v0_6_3"]
assert data[:4] == b"NSO0"
flags = struct.unpack_from("<I", data, 0xC)[0]
assert flags & 7 == 0  # Original file stores all three segments uncompressed.
segments = []
for index, offset in enumerate((0x10, 0x20, 0x30)):
    file_offset, memory_offset, size = struct.unpack_from("<III", data, offset)
    assert file_offset >= 0x100 and file_offset + size <= len(data)
    assert struct.unpack_from("<I", data, 0x60 + 4 * index)[0] == size
    raw = data[file_offset:file_offset + size]
    assert hashlib.sha256(raw).digest() == data[0xA0 + 32 * index:0xC0 + 32 * index]
    segments.append(raw)
payload = segments[2]
for marker in (b"NX2STANDIN-SAV1\0", b"NX2STANDIN-SAC1\0"):
    assert payload.count(marker) == 1
save_at = payload.index(b"NX2STANDIN-SAV1\0")
assert payload[save_at + 16:save_at + 16 + 0x200 + 8] == bytes(0x200 + 8)
assert b"NX2BRERUN-SAV1" not in data

source_root = STANDIN / "upstream/kaihen"
manifest = json.loads((STANDIN / "upstream/source-files.json").read_text())
assert {entry["path"] for entry in manifest} == {
    path.relative_to(source_root).as_posix() for path in source_root.rglob("*") if path.is_file()
}
for entry in manifest:
    source = (source_root / entry["path"]).read_bytes()
    assert len(source) == entry["bytes"]
    assert hashlib.sha256(source).hexdigest() == entry["sha256"]
assert (source_root / "LICENSE").read_bytes() == (STANDIN / "LICENSE").read_bytes()
assert (source_root / "libkaihen/LICENSE").is_file()
source = (source_root / "standin/source/standin.c").read_text()
assert '"NX2STANDIN-SAV1"' in source
assert '"0123456789abcdef"[((half ? lo : hi) >> shift) & 15]' in source
assert "standinSaves.dir[0] && !patched" in source
assert not (STANDIN / "source").exists()  # No custom runtime is built or shipped.

with tempfile.TemporaryDirectory(prefix="brerun-upstream-blob-") as temporary:
    altered = Path(temporary) / "altered.nso"
    for candidate in (data[:-1], data + b"\0", data[:512] + bytes([data[512] ^ 1]) + data[513:]):
        altered.write_bytes(candidate)
        try:
            verifier.verify(altered)
        except ValueError:
            pass
        else:
            raise AssertionError("modified upstream module was accepted")
print("Upstream standin blob, source manifest, config layout and corruption rejection passed")
