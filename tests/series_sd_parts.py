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
    lib.iz_archive_create.argtypes = [ctypes.c_char_p]
    lib.iz_archive_create.restype = ctypes.c_void_p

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
    assert not lib.iz_archive_create(os.fsencode(interrupted.with_name(
        interrupted.name + ".brerun-pending") / "game.nsp.001"))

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

    nup = work / "game.nup"
    nup.write_bytes(data)
    sequence=[]
    dest=work / "nup-parts"
    result=split(nup,dest,cb=lambda _,n,t: sequence.append((n,t)) or True)
    assert result.status==OK and sequence==sorted(sequence) and sequence[-1]==(3*len(data),)*2
    nup0=dest/"game.nup.001"
    assert not lib.iz_archive_create(os.fsencode(nup0)) # never route this to the Switch 1 importer
    assert join(nup0,work/"roundtrip.nup").status==OK and (work/"roundtrip.nup").read_bytes()==data
    for stage in (1,2):
        def stop_check(_,done,total):
            return done<=stage*len(data)
        for func,src in ((split,nup),(join,nup0)):
            out=work/f"cancel-{func.__name__}-{stage}"
            assert func(src,out,cb=stop_check).status==INTERRUPTED and not out.exists()
    for i, pattern in enumerate(("a.nup.{}", "a.{}.nup", "a.nu{}", "a.nup.part{}","a.nup.{}")):
        d=work/f"case{i}"
        d.mkdir()
        names=[d/pattern.format(s) for s in (("aa","ab","ac") if i==4 else ("0","1","2"))]
        for j,p in enumerate(names):
            p.write_bytes(data[j*4096:(j+1)*4096])
        assert join(names[0],d/"whole.nup").status==OK and (d/"whole.nup").read_bytes()==data
        names[1].unlink()
        assert join(names[0],d/"bad.nup").status==INVALID and not (d/"bad.nup").exists()
    (dest/"game.nup.02").write_bytes(data)
    assert join(nup0,work/"dupe.nup").status==INVALID
    print("NUP: six naming layouts, gaps, ambiguous numbering and cancellation in each verification pass passed.")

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

    foreign_stage = work / "foreign-stage"
    changed = False
    def add_foreign_stage_file(_user, done, _total):
        global changed
        if done and not changed:
            (work / "foreign-stage.brerun-pending" / "foreign.txt").write_text("keep")
            changed = True
        return True
    result = split(source, foreign_stage, cb=add_foreign_stage_file)
    assert result.status == IO_ERROR and not foreign_stage.exists()
    assert (work / "foreign-stage.brerun-pending" / "foreign.txt").read_text() == "keep"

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
    (work / "symlink.nsp").symlink_to(source)
    assert split(work / "symlink.nsp", work / "linked-out").status == INVALID
    linked_parts = work / "linked-parts"
    linked_parts.mkdir()
    (linked_parts / "game.nsp.001").symlink_to(parts[0])
    (linked_parts / "game.nsp.002").write_bytes(parts[1].read_bytes())
    assert join(linked_parts / "game.nsp.001", work / "linked-join.nsp").status == INVALID

    raced = work / "raced.nsp"
    raced.write_bytes(data)
    moved = work / "raced-original.nsp"
    changed = False
    def replace_before_open(_user, done, _total):
        global changed
        if not done and not changed:
            raced.rename(moved)
            raced.symlink_to(moved)
            changed = True
        return True
    result = split(raced, work / "race-out", cb=replace_before_open)
    assert result.status == CHANGED and moved.read_bytes() == data
    assert not (work / "race-out").exists()

    raced_parts = work / "raced-parts"
    raced_parts.mkdir()
    (raced_parts / "game.nsp.001").write_bytes(data[:4096])
    (raced_parts / "game.nsp.002").write_bytes(data[4096:])
    moved_part = work / "moved-part"
    changed = False
    def replace_part_before_read(_user, done, _total):
        global changed
        if not done and not changed:
            first = raced_parts / "game.nsp.001"
            first.rename(moved_part)
            first.symlink_to(moved_part)
            changed = True
        return True
    result = join(raced_parts / "game.nsp.001", work / "race-join.nsp", cb=replace_part_before_read)
    assert result.status == IO_ERROR and not (work / "race-join.nsp").exists()

    for location in ("switch/nx2-brerun-test", "iz2s/modules/nx2-brerun"):
        layout = work / "sdmc:" / location
        layout.mkdir(parents=True)
        original = layout / "layout.xci"
        original.write_bytes(data)
        folder = layout / "layout.xci.parts"
        result = split(original, folder, part=4096)
        assert result.status == OK and result.parts == 3
        combined = layout / "layout.joined.xci"
        result = join(folder / "layout.xci.001", combined)
        assert result.status == OK and combined.read_bytes() == data
        assert original.read_bytes() == data
    print("SD Split/Join: exact content, collisions, source changes, cancellation and process cut passed.")
