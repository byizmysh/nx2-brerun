"""Exercise the production SD Split/Join core, including interrupted operations."""
from __future__ import annotations

import ctypes
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]


class Result(ctypes.Structure):
    _fields_ = [
        ("status", ctypes.c_int),
        ("bytes", ctypes.c_uint64),
        ("free_bytes", ctypes.c_uint64),
        ("parts", ctypes.c_uint),
        ("free_known", ctypes.c_bool),
        ("pending", ctypes.c_char * 512),
        ("sha256", ctypes.c_ubyte * 32),
    ]


OK, INVALID, EXISTS, NO_SPACE, INTERRUPTED, CHANGED, IO_ERROR = range(7)
Progress = ctypes.CFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_uint64, ctypes.c_uint64)


with tempfile.TemporaryDirectory(prefix="brerun-sd-parts-") as temporary:
    work = Path(temporary)
    binary = work / "libparts.so"
    subprocess.run([
        "cc", "-std=gnu11", "-D_GNU_SOURCE", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
        "-fPIC", "-shared", "-Isrc", "src/sd_parts.c", "src/switch_archive.c",
        "src/nup_parts.c", "src/nup.c", "src/nup_lz4b.c", "-lcrypto", "-o", str(binary),
    ], check=True, cwd=root)
    lib = ctypes.CDLL(str(binary))
    lib.iz_sd_parts_split.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_uint64,
                                      Progress, ctypes.c_void_p, ctypes.POINTER(Result)]
    lib.iz_sd_parts_join.argtypes = [ctypes.c_char_p, ctypes.c_char_p, Progress,
                                     ctypes.c_void_p, ctypes.POINTER(Result)]

    def split(source: Path, target: Path, part: int = 4096, cb=None) -> Result:
        result = Result()
        callback = Progress(cb or (lambda _user, _done, _total: True))
        lib.iz_sd_parts_split(os.fsencode(source), os.fsencode(target), part,
                              callback, None, ctypes.byref(result))
        return result

    def join(source: Path, target: Path, cb=None) -> Result:
        result = Result()
        callback = Progress(cb or (lambda _user, _done, _total: True))
        lib.iz_sd_parts_join(os.fsencode(source), os.fsencode(target),
                             callback, None, ctypes.byref(result))
        return result

    data = bytes((n * 17 + 3) % 256 for n in range(8197))
    source = work / "game.nsp"
    source.write_bytes(data)

    interrupted = work / "cancelled"
    result = split(source, interrupted, cb=lambda _u, n, _t: n < 4096)
    assert result.status == INTERRUPTED and not interrupted.exists()
    assert Path(os.fsdecode(result.pending)).is_dir()
    assert source.read_bytes() == data
    assert split(source, interrupted).status == EXISTS

    destination = work / "finished"
    result = split(source, destination)
    assert result.status == OK and result.parts == 3 and result.bytes == len(data)
    assert bytes(result.sha256) == hashlib.sha256(data).digest()
    assert source.read_bytes() == data
    parts = [destination / f"game.nsp.{index:03d}" for index in range(1, 4)]
    assert b"".join(path.read_bytes() for path in parts) == data
    assert not Path(os.fsdecode(result.pending)).exists()

    restored = work / "restored.nsp"
    result = join(parts[0], restored)
    assert result.status == OK and result.parts == 3
    assert restored.read_bytes() == data and bytes(result.sha256) == hashlib.sha256(data).digest()
    assert all(path.exists() for path in parts)

    collision = work / "collision"
    collision.mkdir()
    foreign = collision / "foreign.txt"
    foreign.write_text("keep")
    assert split(source, collision).status == EXISTS
    assert foreign.read_text() == "keep"

    arriving = work / "arriving"
    changed = False
    def arriving_dir(_user, done, _total):
        global changed
        if done and not changed:
            arriving.mkdir()
            (arriving / "foreign.txt").write_text("keep")
            changed = True
        return True
    result = split(source, arriving, cb=arriving_dir)
    assert result.status == EXISTS and (arriving / "foreign.txt").read_text() == "keep"
    assert Path(os.fsdecode(result.pending)).is_dir()

    empty_arriving = work / "empty-arriving"
    changed = False
    def arriving_empty(_user, done, _total):
        global changed
        if done and not changed:
            empty_arriving.mkdir()
            changed = True
        return True
    result = split(source, empty_arriving, cb=arriving_empty)
    assert result.status == EXISTS and empty_arriving.is_dir()
    assert Path(os.fsdecode(result.pending)).is_dir()

    incoming = work / "incoming.nsp"
    changed = False
    def arriving_file(_user, done, _total):
        global changed
        if done and not changed:
            incoming.write_text("keep")
            changed = True
        return True
    result = join(parts[0], incoming, cb=arriving_file)
    assert result.status == EXISTS and incoming.read_text() == "keep"
    assert Path(os.fsdecode(result.pending)).is_file()

    mutating = work / "mutating.nsp"
    mutating.write_bytes(data)
    changed = False
    def mutate_source(_user, done, _total):
        global changed
        if done and not changed:
            with mutating.open("r+b") as file:
                file.seek(1000)
                file.write(b"Z")
            changed = True
        return True
    result = split(mutating, work / "changed-split", cb=mutate_source)
    assert result.status == CHANGED and not (work / "changed-split").exists(), result.status
    assert Path(os.fsdecode(result.pending)).is_dir()

    changed = False
    def mutate_part(_user, done, _total):
        global changed
        if done and not changed:
            with parts[1].open("r+b") as file:
                file.seek(0)
                file.write(b"Z")
            changed = True
        return True
    result = join(parts[0], work / "changed-join.nsp", cb=mutate_part)
    assert result.status == CHANGED and not (work / "changed-join.nsp").exists()
    assert Path(os.fsdecode(result.pending)).is_file()

    pid = os.fork()
    if pid == 0:
        def stop_process(_user, done, _total):
            if done:
                os._exit(79)
            return True
        split(source, work / "killed", cb=stop_process)
        os._exit(1)
    _, code = os.waitpid(pid, 0)
    assert os.waitstatus_to_exitcode(code) == 79
    assert source.read_bytes() == data
    assert not (work / "killed").exists()
    assert (work / "killed.brerun-pending").is_dir()
    assert split(source, work / "killed").status == EXISTS

    pid = os.fork()
    if pid == 0:
        def stop_join(_user, done, _total):
            if done:
                os._exit(80)
            return True
        join(parts[0], work / "killed-join.nsp", cb=stop_join)
        os._exit(1)
    _, code = os.waitpid(pid, 0)
    assert os.waitstatus_to_exitcode(code) == 80
    assert not (work / "killed-join.nsp").exists()
    assert (work / "killed-join.nsp.brerun-pending").is_file()
    assert join(parts[0], work / "killed-join.nsp").status == EXISTS

    assert split(source, work / "too-many", part=40).status == INVALID
    assert not (work / "too-many.brerun-pending").exists()
    assert split(source, work / "huge-part", part=0xFF000001).status == INVALID
    assert split(parts[0], work / "no-resplit").status == INVALID
    print("SD Split/Join: exact content, collisions, source changes, cancellation and process cut passed.")
