#!/usr/bin/env python3
"""Exercise the actual FAT-style rename and recovery paths on an isolated directory."""
import ctypes as C
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
DONOR = 0x0100000000001000
CONTENT = Path(f"sdmc:/kaihen/contents/{DONOR:016x}")
HELD = CONTENT.with_name(CONTENT.name + ".kept")
JOURNAL = Path("sdmc:/nx2-flow/.brerun-file-return")
HOME = Path("sdmc:/Games/Favorites/Example")
PREP = Path("sdmc:/nx2-brerun/native-switch/0100000000008000-e5d7d09215fb1234")
CACHE = Path("sdmc:/Games/One.nxbrerun")
SHIM = r"""
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>
#include <unistd.h>
int __real_rename(const char*,const char*);
int __real_unlink(const char*);
static const char *fault;
static const char *cut_rename;
static bool cut_after_rename;
static uint64_t first_program, following_program;
static unsigned probes;
void fail_at(const char *text) { fault=text; }
void cut_rename_at(const char *path, bool after) { cut_rename = path; cut_after_rename = after; }
void set_running_programs(uint64_t first, uint64_t following) {
    first_program = first;
    following_program = following;
    probes = 0;
}
unsigned running_program_probes(void) { return probes; }
uint64_t iz_other_running_program(void) { return probes++ ? following_program : first_program; }
static int fail(const char *p, bool deleting) {
    if (fault && !strncmp(fault,"unlink:",7)) {
        if (!deleting) return 0;
        fault+=7;
    }
    if (!fault || !strstr(p,fault)) return 0;
    fault=NULL; errno=EIO; return 1;
}
int __wrap_rename(const char *a,const char *b) {
    const bool cut = cut_rename && !strcmp(b, cut_rename);
    if (cut && !cut_after_rename) _exit(80);
    const int result = fail(b,false) ? -1 : __real_rename(a,b);
    if (!result && cut && cut_after_rename) _exit(80);
    return result;
}
int __wrap_unlink(const char *a) { return fail(a,true)?-1:__real_unlink(a); }
// In production this result is derived from the source/update hash and game ID.
bool iz_layered_import_stage(const char *p,char stage[256]) {
    if (!strstr(p,"One.nxbrerun")) return false;
    strcpy(stage,"sdmc:/nx2-brerun/native-switch/0100000000008000-e5d7d09215fb1234");
    return true;
}
"""

def write(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)

class Record(C.Structure):
    _fields_ = [("magic", C.c_char*8), ("home", C.c_char*256), ("image", C.c_char*512),
                ("donor",C.c_uint64), ("mask",C.c_uint32), ("kept",C.c_uint32),
                ("overlay",C.c_uint32), ("serial",C.c_uint32)]

with tempfile.TemporaryDirectory() as tmp:
    temp = Path(tmp)
    (temp/"shim.c").write_text(SHIM)
    libpath = temp/"test.so"
    subprocess.run(["cc","-Wall","-Wextra","-Werror","-fPIC","-shared","-fvisibility=hidden",
                    "-ffunction-sections","-fdata-sections","-Wl,--gc-sections","-Wl,--wrap=rename,--wrap=unlink",
                    # Export functions from the test library, drop unrelated cache functions.
                    "-fvisibility=default", "-o", str(libpath), str(ROOT/"src/layered/file_return.c"),
                    str(ROOT/"src/library_cache.c"), str(temp/"shim.c"), "-I", str(ROOT/"src")],check=True)
    # Unused library_cache functions reference console APIs. They are never called here.
    lib = C.CDLL(str(libpath), mode=os.RTLD_LAZY)
    lib.iz_return_detect.argtypes = [C.c_uint64]
    lib.iz_return_find.restype = C.c_uint64
    lib.iz_return_choices.argtypes = [C.c_uint64]
    lib.iz_return_count.restype = C.c_size_t
    lib.iz_return_choice.argtypes = [C.c_size_t]
    lib.iz_return_choice.restype = C.c_char_p
    lib.iz_return_new_home.argtypes = [C.c_char_p, C.c_void_p]
    lib.set_running_programs.argtypes = [C.c_uint64, C.c_uint64]
    lib.set_running_programs.restype = None
    lib.running_program_probes.restype = C.c_uint
    lib.cut_rename_at.argtypes = [C.c_char_p, C.c_bool]
    lib.cut_rename_at.restype = None
    cleaner = C.CFUNCTYPE(C.c_bool,C.c_char_p,C.c_char_p)(lambda ex, home: True)
    lib.iz_return_begin.argtypes = [C.c_uint64,C.c_char_p,C.c_bool,type(cleaner),C.c_void_p,C.c_size_t]
    lib.iz_return_resume.argtypes = [type(cleaner),C.c_void_p,C.c_size_t]
    buf = C.create_string_buffer(768)
    previous = Path.cwd()
    def fixture(case, home=HOME):
        os.chdir(temp); folder=temp/case; folder.mkdir(); os.chdir(folder)
        lib.set_running_programs(0, 0)
        write(CONTENT/"exefs/main",b"guest")
        write(CONTENT/"romfs.bin",b"image")
        target = str(home).removeprefix("sdmc:")
        write(CONTENT/"nx2.ini",f"[romfs]\nimage = {target}/romfs.bin\n".encode())
        write(HELD/"romfs.bin",b"donor-mod")
        write(home/"info.txt",b"title_id=0100000000008000\n")
        write(Path("sdmc:/nx2-flow/save-lfs-1/profile/progress"),b"before")
        assert lib.iz_return_find()==DONOR
        assert lib.iz_return_choices(DONOR)
    def begin(home, create=False):
        buf.value = b""
        return bool(lib.iz_return_begin(DONOR,os.fsencode(home),create,cleaner,buf,len(buf)))
    def resume():
        buf.value = b""
        return bool(lib.iz_return_resume(cleaner,buf,len(buf)))
    def verify(home, image=None):
        assert (home/"exefs/main").read_bytes()==b"guest" and (image or home/"romfs.bin").read_bytes()==b"image"
        assert (CONTENT/"romfs.bin").read_bytes()==b"donor-mod" and not HELD.exists()
        assert Path("sdmc:/nx2-flow/save-lfs-1/profile/progress").read_bytes()==b"before"
        assert not JOURNAL.exists()
    def state_hashes():
        sd = Path("sdmc:")
        return {p: None if p.is_dir() else hashlib.sha256(p.read_bytes()).digest()
                for p in sd.rglob("*")}

    activity_message = b"The previous LayeredFS game is still open"
    active_alias = DONOR + 0x7ab
    layouts = ("switch/nx2-brerun", "iz2s/modules/nx2-brerun")

    def fixture_layout(case, layout):
        home = Path("sdmc:", layout, "Nested", "Example")
        fixture(case, home)
        for root in layouts:
            write(Path("sdmc:", root, "nsz-0100000000008000-layeredfs", "save-lfs-1", "profile", "save.bin"),
                  f"progress in {root}".encode())
        return home

    def verify_layout_saves():
        for root in layouts:
            save = Path("sdmc:", root, "nsz-0100000000008000-layeredfs", "save-lfs-1", "profile", "save.bin")
            assert save.read_bytes() == f"progress in {root}".encode()

    def refuse_resume_while_active():
        before = state_hashes()
        lib.set_running_programs(active_alias, active_alias)
        assert not resume() and activity_message in buf.value
        assert lib.running_program_probes() == 1 and state_hashes() == before

    def check_live_start():
        for i, layout in enumerate(layouts):
            home = fixture_layout(f"live-start-{i}", layout)
            new = Path("sdmc:/nx2-brerun/games/New")
            new.parent.mkdir(parents=True)
            before = state_hashes()
            lib.set_running_programs(active_alias, active_alias)
            assert not begin(home) and activity_message in buf.value
            assert lib.running_program_probes() == 1
            assert not begin(new, True) and activity_message in buf.value
            assert not new.exists() and not JOURNAL.exists() and state_hashes() == before

            # Same low bits in a different program family cannot veto this recovery.
            unrelated = 0x04000000000017ab if i else DONOR + 0x1000
            lib.set_running_programs(unrelated, unrelated)
            assert begin(home), buf.value
            verify(home)
            verify_layout_saves()

    def check_live_between_probes():
        for i, layout in enumerate(layouts):
            home = fixture_layout(f"live-second-probe-{i}", layout)
            before = state_hashes()
            lib.set_running_programs(0, active_alias)
            assert not begin(home) and activity_message in buf.value
            assert lib.running_program_probes() == 2 and JOURNAL.is_file()
            unchanged = state_hashes()
            del unchanged[JOURNAL]
            assert unchanged == before
            record = Record.from_buffer_copy(JOURNAL.read_bytes())
            assert record.donor == DONOR and os.fsdecode(record.home) == str(home)

            refuse_resume_while_active()
            lib.set_running_programs(0, 0)
            assert resume(), buf.value
            verify(home)
            verify_layout_saves()

    def cut_recovery(home, rename_target, after):
        pid = os.fork()
        if not pid:
            target = os.fsencode(rename_target)
            lib.cut_rename_at(target, after)
            begin(home)
            os._exit(81)
        _, status = os.waitpid(pid, 0)
        assert os.WIFEXITED(status) and os.WEXITSTATUS(status) == 80, (rename_target, after, status)

    def check_live_after_cuts():
        for i, layout in enumerate(layouts):
            for label, after in (("claim", False), ("claim", True), ("romfs", False), ("romfs", True)):
                home = fixture_layout(f"live-cut-{i}-{label}-{after}", layout)
                claim = home / f".brerun-return-{DONOR:016x}-0"
                part = home / "romfs.bin"
                cut_recovery(home, claim if label == "claim" else part, after)
                assert JOURNAL.is_file() and HELD.is_dir()
                assert CONTENT.exists() == (label == "claim" and not after)
                assert claim.exists() == (label != "claim" or after)
                assert (home / "exefs/main").exists() == (label == "romfs")
                assert part.exists() == (label == "romfs" and after)
                refuse_resume_while_active()
                unrelated = 0 if after else DONOR + 0x1000
                lib.set_running_programs(unrelated, unrelated)
                assert resume(), (label, after, buf.value)
                verify(home)
                verify_layout_saves()

    def check_invalid_live_journals():
        for i, layout in enumerate(layouts):
            home = fixture_layout(f"live-invalid-journal-{i}", layout)
            cut_recovery(home, home / "romfs.bin", False)
            raw = JOURNAL.read_bytes()
            no_donor = Record.from_buffer_copy(raw)
            no_donor.donor = 0
            bad_magic = Record.from_buffer_copy(raw)
            bad_magic.magic = b"UNKNOWN"
            for invalid in (raw[:-1], raw + b"\0", bytes(no_donor), bytes(bad_magic)):
                JOURNAL.write_bytes(invalid)
                before = state_hashes()
                lib.set_running_programs(active_alias, active_alias)
                assert not resume() and b"Could not verify the file recovery record" in buf.value
                assert lib.running_program_probes() == 0 and state_hashes() == before
            JOURNAL.write_bytes(raw)
            refuse_resume_while_active()
            lib.set_running_programs(0, 0)
            assert resume(), buf.value
            verify(home)
            verify_layout_saves()

    try:
        # Discovery never writes. Both launch layouts and nested game folders participate.
        fixture("discovery")
        for root in ("iz2s/modules/nx2-brerun","switch/nx2-brerun","nx2","nx2-relink","switch/nx2-relink","nx2-flow/games","nx2-brerun/games"):
            Path("sdmc:",root,"Other").mkdir(parents=True)
        assert lib.iz_return_choices(DONOR) and lib.iz_return_suggested()
        found={os.fsdecode(lib.iz_return_choice(i)) for i in range(lib.iz_return_count())}
        assert len(found)==8 and os.fsdecode(lib.iz_return_choice(0))==str(HOME)
        lib.iz_return_clear()  # cancel
        assert (CONTENT/"exefs/main").exists() and HELD.exists() and not JOURNAL.exists()
        assert begin(HOME); verify(HOME)
        assert lib.iz_return_detect(DONOR)==0  # donor image, without game code
        write(CONTENT/"romfs.whole",b""); assert lib.iz_return_detect(DONOR)==0

        for i, stop in enumerate((b"/exefs",b"/Example/romfs.bin",os.fsencode(CONTENT),b"unlink:"+os.fsencode(JOURNAL))):
            fixture("interrupt"+str(i))
            lib.fail_at(stop)
            assert not begin(HOME) and JOURNAL.exists(), (stop,buf.value)
            assert resume(), (stop,buf.value)
            verify(HOME)
        check_live_start()
        check_live_between_probes()
        check_live_after_cuts()
        check_invalid_live_journals()
        fixture("collision")
        write(HOME/"exefs.nsp",b"existing")
        assert not begin(HOME) and (HOME/"exefs.nsp").read_bytes()==b"existing"
        (HOME/"exefs.nsp").unlink()
        write(HOME/"romfs.bin",b"existing image")
        assert not begin(HOME) and not JOURNAL.exists() and (CONTENT/"romfs.bin").exists()
        for bad in (b"..",b".",b"foo/bar",b"save-lfs-1",b"bad:",b"trailing.",b"bad\\name"):
            assert not lib.iz_return_new_home(bad,buf)
        for path in (HOME/"../Example", Path("sdmc:/kaihen/contents/trap"), Path("sdmc:/Games/save-lfs-1/wrong")):
            assert not begin(path)
        # A symlinked ancestor cannot select a destination outside the library.
        Path("outside/empty").mkdir(parents=True)
        Path("sdmc:/Games/link").symlink_to(Path("outside").absolute(),target_is_directory=True)
        assert not begin("sdmc:/Games/link/empty")
        assert begin(Path("sdmc:/nx2-brerun/games/Recovered"), True)
        verify(Path("sdmc:/nx2-brerun/games/Recovered"))

        fixture("borrowed")
        write(PREP/"info.txt",b"title_id=0100000000008000\nborrow_romfs=1\n")
        CACHE.mkdir()
        write(CONTENT/"nx2.ini",b"[romfs]\nimage = /Games/One.nxbrerun/romfs.bin\n")
        assert lib.iz_return_choices(DONOR) and os.fsdecode(lib.iz_return_choice(0))==str(PREP)
        lib.fail_at(b"/One.nxbrerun/romfs.bin")
        assert not begin(PREP) and JOURNAL.exists()
        original=JOURNAL.read_bytes()
        Path("outside/One.nxbrerun").mkdir(parents=True)
        Path("sdmc:/Games/link").symlink_to(Path("outside").absolute(),target_is_directory=True)
        for malicious in (b"sdmc:/Games/link/One.nxbrerun/romfs.bin",
                          b"sdmc:/Games/../Games/One.nxbrerun/romfs.bin",
                          b"sdmc:/Games/save-lfs-1/One.nxbrerun/romfs.bin"):
            record=Record.from_buffer_copy(original)
            record.image=malicious
            JOURNAL.write_bytes(bytes(record))
            assert not resume() and not Path("outside/One.nxbrerun/romfs.bin").exists()
        JOURNAL.write_bytes(original); assert resume(); verify(PREP,CACHE/"romfs.bin")
        fixture("overlay")
        write(CONTENT/"unknown.mod",b"keep")
        write(CONTENT/"romfs/extra",b"overlay")
        assert begin(HOME); verify(HOME)
        assert (HOME/"romfs-left-in-place/extra").read_bytes()==b"overlay"
        assert next(HOME.glob(".brerun-return-*/unknown.mod")).read_bytes()==b"keep"
        # Automatic replacement uses the full derived target, including the import generation.
        import_root = C.create_string_buffer(256)
        assert lib.iz_find_prepared_import(b"sdmc:/nx2-brerun/native-switch/0100000000008000-e5d7d09215fb1235", import_root) == 0
        for library in ("Games","nx2-relink","iz2s/modules/nx2-brerun","nx2-flow/games","nx2-brerun/games",
                        "nx2","switch/nx2-brerun","switch/nx2-relink"):
            with tempfile.TemporaryDirectory(dir=temp) as tree:
                os.chdir(tree)
                try:
                    candidate = Path("sdmc:")/library/"Nested"/"One.nxbrerun"
                    candidate.mkdir(parents=True)
                    assert lib.iz_find_prepared_import(os.fsencode(str(PREP)), import_root)
                    assert os.fsdecode(import_root.value)==str(candidate)
                    candidate.rename(candidate.with_name(".hidden.nxbrerun"))
                    assert not lib.iz_find_prepared_import(os.fsencode(str(PREP)), import_root)
                finally:
                    os.chdir(temp)
        print("PASS file return: eight roots, inferred/selected/new folders, cancel, save isolation, mods, no overwrite, unsafe paths, four restart points, shared image and preserved extras")
        print("PASS live file return guard: both layouts, no live-start writes, second probe, process cuts, unchanged files and journals, invalid records, and safe retry")
    finally:
        os.chdir(previous)
