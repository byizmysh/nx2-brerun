#!/usr/bin/env python3
"""Exercise the actual FAT-style rename and recovery paths on an isolated directory."""
import ctypes as C
import hashlib
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile

from layered_sd_saves import RUN, function, stand_in_helpers

ROOT = Path(__file__).resolve().parents[1]
DONOR = 0x0100000000001000
CONTENT = Path(f"sdmc:/kaihen/contents/{DONOR:016x}")
HELD = CONTENT.with_name(CONTENT.name + ".kept")
JOURNAL = Path("sdmc:/switch/nx2-brerun/.brerun-file-return")
HOME = Path("sdmc:/Games/Favorites/Example")
PREP = Path("sdmc:/nx2-brerun/native-switch/0100000000008000-e5d7d09215fb1234")
CACHE = Path("sdmc:/Games/One.nxbrerun")
SHIM = r"""
#define _GNU_SOURCE
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>
#include <sys/stat.h>
#include <unistd.h>
#include "layered/file_return.h"
#include "sd_rename.h"
#define FS_MAX_PATH 0x301
int __real_renameat2(int,const char*,int,const char*,unsigned);
int __real_unlink(const char*);
int __real_fsync(int);
static const char *fault;
static const char *cut_rename, *cut_rename_source;
static const char *collision;
static const char *replace_after, *replacement_file, *replacement_record;
static const char *sync_fault, *sync_wait_missing;
static bool cut_after_rename, collision_directory;
static bool sync_prefix;
static unsigned collisions, sync_faults;
static uint64_t first_program, following_program;
static unsigned probes;
void fail_at(const char *text) { fault=text; }
void cut_rename_at(const char *path, bool after) {
    cut_rename = path; cut_rename_source = NULL; cut_after_rename = after;
}
void cut_rename_from(const char *source, const char *path, bool after) {
    cut_rename_at(path, after); cut_rename_source = source;
}
void collide_at(const char *path, bool directory) {
    collision = path;
    collision_directory = directory;
    collisions = 0;
}
unsigned rename_collisions(void) { return collisions; }
void replace_record_after(const char *target, const char *replacement, const char *record) {
    replace_after = target;
    replacement_file = replacement;
    replacement_record = record;
}
void fail_sync_at(const char *path, bool prefix, const char *missing) {
    sync_fault = path;
    sync_prefix = prefix;
    sync_wait_missing = missing;
    sync_faults = 0;
}
unsigned sync_fault_count(void) { return sync_faults; }
void set_running_programs(uint64_t first, uint64_t following) {
    first_program = first;
    following_program = following;
    probes = 0;
}
unsigned running_program_probes(void) { return probes; }
uint64_t iz_other_running_program(void) { return probes++ ? following_program : first_program; }
static int fail(const char *p, bool deleting) {
    const char *target = fault;
    if (target && !strncmp(target,"unlink:",7)) {
        if (!deleting) return 0;
        target+=7;
    }
    if (!target || (!strncmp(target,"exact:",6) ? strcmp(p,target+6) : !strstr(p,target))) return 0;
    fault=NULL; errno=EIO; return 1;
}
int __wrap_renameat2(int from, const char *a, int to, const char *b, unsigned flags) {
    const bool cut = cut_rename && !strcmp(b, cut_rename) && (!cut_rename_source || !strcmp(a, cut_rename_source));
    if (cut && !cut_after_rename) _exit(80);
    assert(from == AT_FDCWD && to == AT_FDCWD && flags == RENAME_NOREPLACE);
    if (collision && !strcmp(b, collision)) {
        collision = NULL;
        ++collisions;
        if (collision_directory) assert(!mkdir(b, 0700));
        else {
            const char foreign[] = "foreign destination";
            int fd = open(b, O_CREAT | O_EXCL | O_WRONLY, 0600);
            assert(fd >= 0);
            assert(write(fd, foreign, sizeof foreign - 1) == (ssize_t)(sizeof foreign - 1) && !close(fd));
        }
    }
    const int result = fail(b,false) ? -1 : __real_renameat2(from,a,to,b,flags);
    if (!result && replace_after && !strcmp(b, replace_after)) {
        replace_after = NULL;
        assert(!rename(replacement_file, replacement_record));
    }
    if (!result && cut && cut_after_rename) _exit(80);
    return result;
}
int __wrap_unlink(const char *a) { return fail(a,true)?-1:__real_unlink(a); }
int __wrap_fsync(int fd) {
    if (sync_fault && (!sync_wait_missing || access(sync_wait_missing, F_OK))) {
        char link[64], path[PATH_MAX];
        snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
        const ssize_t length = readlink(link, path, sizeof path - 1);
        assert(length >= 0);
        path[length] = 0;
        const char *sd = strstr(path, "/sdmc:/");
        if (sd && (sync_prefix ? !strncmp(sd + 1, sync_fault, strlen(sync_fault)) : !strcmp(sd + 1, sync_fault))) {
            sync_fault = NULL;
            ++sync_faults;
            errno = ENOSPC;
            return -1;
        }
    }
    return __real_fsync(fd);
}
// In production this result is derived from the source/update hash and game ID.
bool iz_layered_import_stage(const char *p,char stage[256]) {
    if (!strstr(p,"One.nxbrerun")) return false;
    strcpy(stage,"sdmc:/nx2-brerun/native-switch/0100000000008000-e5d7d09215fb1234");
    return true;
}
"""

LANGUAGE = (ROOT / "src/layered/game_language.c").read_text()
LANGUAGE_NAMES = "\n".join(line for line in LANGUAGE.splitlines() if line.startswith(
    ("#define SAVED_SUFFIX ", "#define PENDING_SUFFIX ", "static const char *const modules[] ")))
LANGUAGE_HELPERS = LANGUAGE_NAMES + "\n" + "\n".join(
    function(LANGUAGE, name) for name in ("retire_language_file", "restore_game_sdk", "iz_layered_return_game_sdk"))
STAND_IN_CALLBACK = function(RUN, "restore_returned_exefs") + r"""
bool fixture_orphan_stand_in(const char *exefs, const char *home) {
    return restore_returned_exefs(exefs, home);
}
bool fixture_normal_stand_in(const char *exefs, const char *home) {
    return stand_in_out(exefs, home);
}
"""

def write(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)

class LegacyRecord(C.Structure):
    _fields_ = [("magic", C.c_char*8), ("home", C.c_char*256), ("image", C.c_char*512),
                ("donor",C.c_uint64), ("mask",C.c_uint32), ("kept",C.c_uint32),
                ("overlay",C.c_uint32), ("serial",C.c_uint32)]

class Record(LegacyRecord):
    _fields_ = [("nonce", C.c_uint64)]

class PartRecord(C.Structure):
    _fields_ = [("operation", Record), ("index", C.c_uint64), ("digest", C.c_ubyte*32)]

assert C.sizeof(LegacyRecord) == 800 and C.sizeof(Record) == 808 and C.sizeof(PartRecord) == 848

with tempfile.TemporaryDirectory() as tmp:
    temp = Path(tmp)
    (temp/"shim.c").write_text(SHIM + stand_in_helpers() + LANGUAGE_HELPERS + STAND_IN_CALLBACK)
    libpath = temp/"test.so"
    subprocess.run(["cc","-Wall","-Wextra","-Werror","-fPIC","-shared","-fvisibility=hidden",
                    "-ffunction-sections","-fdata-sections","-Wl,--gc-sections","-Wl,--wrap=renameat2,--wrap=unlink,--wrap=fsync",
                    # Export functions from the test library, drop unrelated cache functions.
                    "-fvisibility=default", "-o", str(libpath), str(ROOT/"src/layered/file_return.c"),
                    str(ROOT/"src/library_cache.c"), str(ROOT/"src/save_backup.c"), str(temp/"shim.c"),
                    "-I", str(ROOT/"src"), "-lcrypto"],check=True)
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
    lib.cut_rename_from.argtypes = [C.c_char_p, C.c_char_p, C.c_bool]
    lib.cut_rename_from.restype = None
    lib.collide_at.argtypes = [C.c_char_p, C.c_bool]
    lib.collide_at.restype = None
    lib.rename_collisions.restype = C.c_uint
    lib.replace_record_after.argtypes = [C.c_char_p, C.c_char_p, C.c_char_p]
    lib.replace_record_after.restype = None
    lib.fail_sync_at.argtypes = [C.c_char_p, C.c_bool, C.c_char_p]
    lib.fail_sync_at.restype = None
    lib.sync_fault_count.restype = C.c_uint
    cleaner = C.CFUNCTYPE(C.c_bool,C.c_char_p,C.c_char_p)(lambda ex, home: True)
    orphan_stand_in = type(cleaner)(("fixture_orphan_stand_in", lib))
    normal_stand_in = type(cleaner)(("fixture_normal_stand_in", lib))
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
    def begin(home, create=False, restore=cleaner):
        buf.value = b""
        return bool(lib.iz_return_begin(DONOR,os.fsencode(home),create,restore,buf,len(buf)))
    def resume(restore=cleaner):
        buf.value = b""
        return bool(lib.iz_return_resume(restore,buf,len(buf)))
    def verify(home, image=None):
        assert (home/"exefs/main").read_bytes()==b"guest" and (image or home/"romfs.bin").read_bytes()==b"image"
        assert (CONTENT/"romfs.bin").read_bytes()==b"donor-mod" and not HELD.exists()
        assert Path("sdmc:/nx2-flow/save-lfs-1/profile/progress").read_bytes()==b"before"
        assert not JOURNAL.exists()
    def state_hashes():
        sd = Path("sdmc:")
        return {p: None if p.is_dir() else hashlib.sha256(p.read_bytes()).digest()
                for p in sd.rglob("*")}

    def ownership_marker(root, role, nonce):
        return root / f".brerun-return-{role}-{nonce:016x}"

    def part_marker(claim, index, nonce):
        return claim / f".brerun-return-part-{index}-{nonce:016x}"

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
            raw = JOURNAL.read_bytes()
            record = Record.from_buffer_copy(raw)
            assert record.donor == DONOR and os.fsdecode(record.home) == str(home)
            guest = ownership_marker(CONTENT, "guest", record.nonce)
            donor = ownership_marker(HELD, "donor", record.nonce)
            assert guest.read_bytes() == raw and donor.read_bytes() == raw
            unchanged = state_hashes()
            for added in (JOURNAL, guest, donor):
                del unchanged[added]
            assert unchanged == before

            refuse_resume_while_active()
            lib.set_running_programs(0, 0)
            assert resume(), buf.value
            verify(home)
            verify_layout_saves()

    def cut_recovery(home, rename_target, after, restore=cleaner, *, source=None):
        pid = os.fork()
        if not pid:
            target = os.fsencode(rename_target)
            if source is None:
                lib.cut_rename_at(target, after)
            else:
                source_bytes = os.fsencode(source)
                lib.cut_rename_from(source_bytes, target, after)
            begin(home, restore=restore)
            os._exit(81)
        _, status = os.waitpid(pid, 0)
        assert os.WIFEXITED(status) and os.WEXITSTATUS(status) == 80, (source, rename_target, after, status)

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
            no_nonce = Record.from_buffer_copy(raw)
            no_nonce.nonce = 0
            bad_magic = Record.from_buffer_copy(raw)
            bad_magic.magic = b"UNKNOWN"
            legacy_magic = Record.from_buffer_copy(raw)
            legacy_magic.magic = b"NX2RET1"
            for invalid in (raw[:-1], raw + b"\0", bytes(no_donor), bytes(no_nonce),
                            bytes(bad_magic), bytes(legacy_magic)):
                JOURNAL.write_bytes(invalid)
                before = state_hashes()
                lib.set_running_programs(active_alias, active_alias)
                assert not resume() and b"Could not verify the file recovery record" in buf.value
                assert lib.running_program_probes() == 0 and state_hashes() == before
            JOURNAL.write_bytes(raw)
            refuse_resume_while_active()
            lib.set_running_programs(0, 0)
            prior = Path("sdmc:/nx2-flow/.brerun-file-return")
            write(prior, raw)
            before = state_hashes()
            assert not resume() and state_hashes() == before
            JOURNAL.unlink()
            assert resume(), buf.value
            assert not prior.exists() and not JOURNAL.exists()
            verify(home)
            verify_layout_saves()

    foreign_bytes = b"foreign destination"

    def inject_collision(home, destination, directory):
        target = os.fsencode(destination)
        lib.collide_at(target, directory)
        assert not begin(home) and lib.rename_collisions() == 1, (destination, buf.value)
        if directory:
            assert destination.is_dir() and not list(destination.iterdir())
        else:
            assert destination.read_bytes() == foreign_bytes

    def assert_conflict_retry_keeps_everything():
        before = state_hashes()
        assert not resume(), buf.value
        assert state_hashes() == before

    def check_journal_publication_collision():
        for i, layout in enumerate(layouts):
            home = fixture_layout(f"rename-journal-{i}", layout)
            fixed = JOURNAL.with_name(JOURNAL.name + ".tmp")
            numbered = JOURNAL.with_name(f"{JOURNAL.name}.tmp-{DONOR:016x}-0-0")
            write(fixed, b"legacy temporary journal")
            write(numbered, b"foreign numbered journal")
            before = state_hashes()
            inject_collision(home, JOURNAL, False)
            after = state_hashes()
            assert all(p in after and after[p] == digest for p, digest in before.items())
            assert (CONTENT / "exefs/main").read_bytes() == b"guest" and not (home / "exefs").exists()
            assert_conflict_retry_keeps_everything()
            JOURNAL.unlink()  # Remove only the test's deliberately inserted destination.
            assert begin(home), buf.value
            verify(home)
            verify_layout_saves()
            assert fixed.read_bytes() == b"legacy temporary journal"
            assert numbered.read_bytes() == b"foreign numbered journal"

    def check_claim_collision():
        for i, layout in enumerate(layouts):
            home = fixture_layout(f"rename-claim-{i}", layout)
            claim = home / f".brerun-return-{DONOR:016x}-0"
            before = state_hashes()
            inject_collision(home, claim, True)
            assert JOURNAL.exists()
            after = state_hashes()
            raw = JOURNAL.read_bytes()
            record = Record.from_buffer_copy(raw)
            guest = ownership_marker(CONTENT, "guest", record.nonce)
            donor = ownership_marker(HELD, "donor", record.nonce)
            assert guest.read_bytes() == raw and donor.read_bytes() == raw
            assert set(after) - set(before) == {JOURNAL, claim, guest, donor}
            assert all(after[p] == digest for p, digest in before.items())
            claim_inode = claim.stat().st_ino
            assert_conflict_retry_keeps_everything()
            assert claim.stat().st_ino == claim_inode
            assert (CONTENT / "exefs/main").read_bytes() == b"guest"
            assert (HELD / "romfs.bin").read_bytes() == b"donor-mod"
            claim.rmdir()
            assert resume(), buf.value
            verify(home)
            verify_layout_saves()

    def check_content_and_donor_collisions():
        for i, layout in enumerate(layouts):
            for kind in ("file", "directory", "donor"):
                home = fixture_layout(f"rename-{kind}-{i}", layout)
                claim = home / f".brerun-return-{DONOR:016x}-0"
                if kind == "file":
                    target = home / "romfs.bin"
                elif kind == "directory":
                    target = home / "exefs"
                else:
                    target = CONTENT
                inject_collision(home, target, kind != "file")
                assert JOURNAL.exists() and (HELD / "romfs.bin").read_bytes() == b"donor-mod"
                if kind == "file":
                    assert (claim / "romfs.bin").read_bytes() == b"image"
                    assert (home / "exefs/main").read_bytes() == b"guest"
                elif kind == "directory":
                    assert (claim / "exefs/main").read_bytes() == b"guest"
                    assert (claim / "romfs.bin").read_bytes() == b"image" and not (home / "romfs.bin").exists()
                else:
                    assert (home / "romfs.bin").read_bytes() == b"image"
                    assert (home / "exefs/main").read_bytes() == b"guest"
                assert_conflict_retry_keeps_everything()
                if kind == "file":
                    target.unlink()
                else:
                    target.rmdir()
                assert resume(), (kind, buf.value)
                verify(home)
                verify_layout_saves()

    def check_descriptor_collisions():
        for i, layout in enumerate(layouts):
            for to_active in (False, True):
                home = fixture_layout(f"rename-descriptor-{i}-{to_active}", layout)
                claim = home / f".brerun-return-{DONOR:016x}-0"
                active = claim / "exefs/main.npdm"
                aside = claim / ".retained-main.npdm"
                original = claim / ".brerun-memory.original"
                write(CONTENT / "exefs/main.npdm", b"active descriptor")
                write(CONTENT / ".brerun-memory.original", b"original descriptor")
                target = active if to_active else aside
                untouched = aside if to_active else active
                inject_collision(home, target, False)
                assert JOURNAL.exists() and not (home / "exefs").exists()
                assert untouched.read_bytes() == b"active descriptor"
                assert original.read_bytes() == b"original descriptor"
                assert_conflict_retry_keeps_everything()
                target.unlink()
                assert resume(), (to_active, buf.value)
                verify(home)
                verify_layout_saves()
                assert (home / "exefs/main.npdm").read_bytes() == b"original descriptor"
                assert aside.read_bytes() == b"active descriptor"

    descriptor_active = Path("exefs/main.npdm")
    descriptor_native = Path(".brerun-memory.original")
    descriptor_flow = Path("exefs/main.npdm.game.nx2")
    descriptor_marker = Path("exefs/main.npdm.nx2")
    retained_native = Path(".retained-main.npdm")
    retained_flow = Path(".retained-main.npdm.nx2-flow")
    retained_marker = Path(".retained-main.npdm.nx2-mark")
    game_title = 0x0100000000008000

    def make_npdm(title, stack):
        descriptor = bytearray(0x110)
        descriptor[:4] = b"META"
        struct.pack_into("<I", descriptor, 0x1C, stack)
        struct.pack_into("<4I", descriptor, 0x70, 0x80, 0x80, 0x100, 0x10)
        descriptor[0x80:0x84] = b"ACI0"
        struct.pack_into("<Q", descriptor, 0x90, title)
        descriptor[0x100:0x110] = b"synthetic policy"
        return bytes(descriptor)

    working_native = make_npdm(DONOR, 0x500000)
    working_flow = make_npdm(DONOR, 0x400000)
    guest_original = make_npdm(game_title, 0x300000)

    def nested_descriptor():
        write(CONTENT / descriptor_active, working_native)
        write(CONTENT / descriptor_native, working_flow)
        write(CONTENT / descriptor_flow, guest_original)
        write(CONTENT / descriptor_marker, b"")

    def verify_nested_descriptor(home):
        verify(home)
        verify_layout_saves()
        claim = home / f".brerun-return-{DONOR:016x}-0"
        assert (home / descriptor_active).read_bytes() == guest_original
        assert (claim / retained_native).read_bytes() == working_native
        assert (claim / retained_flow).read_bytes() == working_flow
        assert (claim / retained_marker).read_bytes() == b""
        assert not any((claim / source).exists() for source in (descriptor_native, descriptor_flow, descriptor_marker))
        assert not (home / descriptor_flow).exists() and not (home / descriptor_marker).exists()

    def check_nested_descriptor_cuts():
        renames = ((descriptor_active, retained_native), (descriptor_native, descriptor_active),
                   (descriptor_active, retained_flow), (descriptor_marker, retained_marker),
                   (descriptor_flow, descriptor_active))
        for i, layout in enumerate(layouts):
            for step, (source, target) in enumerate(renames):
                for after in (False, True):
                    home = fixture_layout(f"nested-descriptor-cut-{i}-{step}-{after}", layout)
                    claim = home / f".brerun-return-{DONOR:016x}-0"
                    nested_descriptor()
                    cut_recovery(home, claim / target, after, source=claim / source)
                    assert JOURNAL.exists() and HELD.exists() and not (home / "exefs").exists()
                    assert not list(claim.glob(".brerun-return-part-0-*"))
                    if step == len(renames) - 1:
                        assert not (claim / descriptor_marker).exists(), "retire the marker before reinstalling the guest"
                    assert resume(), (step, after, buf.value)
                    verify_nested_descriptor(home)

            # Reconstruct the genuine v175 dead end using its claim layout and
            # exactly the two native descriptor renames it finishes before pausing.
            home = fixture_layout(f"nested-descriptor-v175-prefix-{i}", layout)
            claim = home / f".brerun-return-{DONOR:016x}-0"
            nested_descriptor()
            cut_recovery(home, claim, True)
            (claim / descriptor_active).rename(claim / retained_native)
            (claim / descriptor_native).rename(claim / descriptor_active)
            assert resume(), buf.value
            verify_nested_descriptor(home)

    def check_descriptor_flush_failures():
        for i, layout in enumerate(layouts):
            for name in (descriptor_native, descriptor_marker, descriptor_flow):
                for sync_exefs in (False, True):
                    home = fixture_layout(f"descriptor-sync-{i}-{name.name}-{sync_exefs}", layout)
                    claim = home / f".brerun-return-{DONOR:016x}-0"
                    nested_descriptor()
                    cut_recovery(home, claim, True)
                    path = os.fsencode(claim / "exefs" if sync_exefs else claim)
                    source = os.fsencode(claim / name)
                    lib.fail_sync_at(path, False, source)
                    assert not resume() and lib.sync_fault_count() == 1, (name, sync_exefs, buf.value)
                    assert not (claim / name).exists() and JOURNAL.exists() and HELD.exists()
                    assert not list(claim.glob(".brerun-return-part-0-*")) and not (home / "exefs").exists()
                    if name == descriptor_marker:
                        assert not (claim / descriptor_active).exists()
                        assert (claim / descriptor_flow).read_bytes() == guest_original
                    assert resume(), (name, sync_exefs, buf.value)
                    verify_nested_descriptor(home)

    def check_flow_descriptor_without_backup():
        for i, layout in enumerate(layouts):
            for outer in (False, True):
                renames = [(descriptor_marker, retained_marker)]
                if outer:
                    renames.append((descriptor_native, retained_flow))
                for source, target in renames:
                    for after in (False, True):
                        home = fixture_layout(f"flow-marker-only-{i}-{outer}-{target.name}-{after}", layout)
                        claim = home / f".brerun-return-{DONOR:016x}-0"
                        write(CONTENT / descriptor_active, working_native if outer else working_flow)
                        if outer:
                            write(CONTENT / descriptor_native, working_flow)
                        write(CONTENT / descriptor_marker, b"")
                        cut_recovery(home, claim / target, after, source=claim / source)
                        assert not (claim / descriptor_active).exists()
                        assert resume(), buf.value
                        verify(home)
                        verify_layout_saves()
                        assert not (home / descriptor_active).exists() and not (home / descriptor_marker).exists()
                        assert (claim / retained_marker).read_bytes() == b""
                        assert (claim / retained_flow).read_bytes() == working_flow
                        if outer:
                            assert (claim / retained_native).read_bytes() == working_native

            home = fixture_layout(f"flow-marker-before-active-{i}", layout)
            claim = home / f".brerun-return-{DONOR:016x}-0"
            write(CONTENT / descriptor_marker, b"")
            assert begin(home), buf.value
            verify(home)
            verify_layout_saves()
            assert (claim / retained_marker).read_bytes() == b""
            assert not (home / descriptor_active).exists() and not (claim / retained_flow).exists()

            # The active descriptor marked as made by nx2-flow belongs to the
            # host. Its valid but different Program ID is not a game-folder hint.
            home = fixture_layout(f"flow-marker-title-discovery-{i}", layout)
            donor_alias = DONOR + 0x800
            other = home.with_name("Host export")
            write(other / "info.txt", f"title_id={donor_alias:016x}\n".encode())
            (CONTENT / "nx2.ini").unlink()
            write(CONTENT / descriptor_active, make_npdm(donor_alias, 0x400000))
            assert lib.iz_return_choices(DONOR) and lib.iz_return_suggested()
            assert os.fsdecode(lib.iz_return_choice(0)) == str(other)
            write(CONTENT / descriptor_marker, b"")
            state = state_hashes()
            assert lib.iz_return_choices(DONOR) and not lib.iz_return_suggested()
            assert state_hashes() == state

    def check_v175_descriptor_marker_prefix():
        for i, layout in enumerate(layouts):
            for guest_already_active in (False, True):
                home = fixture_layout(f"flow-marker-v175-prefix-{i}-{guest_already_active}", layout)
                claim = home / f".brerun-return-{DONOR:016x}-0"
                write(CONTENT / descriptor_active, working_native)
                source = descriptor_flow if guest_already_active else descriptor_native
                write(CONTENT / source, guest_original if guest_already_active else working_flow)
                write(CONTENT / descriptor_marker, b"")
                cut_recovery(home, claim, True)
                # v175 installed the backup before the new recovery code was
                # able to retire Flow's marker or seal the returned ExeFS.
                (claim / descriptor_active).rename(claim / retained_native)
                (claim / source).rename(claim / descriptor_active)
                assert not list(claim.glob(".brerun-return-part-0-*"))
                if guest_already_active:
                    info = home / "info.txt"
                    original_info = info.read_bytes()
                    write(info, b"name=Example\n")
                    assert_conflict_retry_keeps_everything()
                    write(info, original_info)
                assert resume(), (guest_already_active, buf.value)
                verify(home)
                verify_layout_saves()
                assert (claim / retained_native).read_bytes() == working_native
                assert (claim / retained_marker).read_bytes() == b""
                assert not (home / descriptor_marker).exists()
                if guest_already_active:
                    assert (home / descriptor_active).read_bytes() == guest_original
                    assert not (claim / retained_flow).exists()
                else:
                    assert not (home / descriptor_active).exists()
                    assert (claim / retained_flow).read_bytes() == working_flow

    def check_nested_descriptor_preflight():
        for i, layout in enumerate(layouts):
            for node in (retained_native, retained_flow, retained_marker, descriptor_marker):
                home = fixture_layout(f"nested-descriptor-preflight-{i}-{node.name}", layout)
                claim = home / f".brerun-return-{DONOR:016x}-0"
                nested_descriptor()
                cut_recovery(home, claim, True)
                blocked = claim / node
                write(blocked, b"pre-existing foreign file")
                assert_conflict_retry_keeps_everything()
                if node == descriptor_marker:
                    blocked.unlink()
                    blocked.mkdir()
                    assert_conflict_retry_keeps_everything()
                    blocked.rmdir()
                    write(blocked, b"")
                else:
                    blocked.unlink()
                assert resume(), (node, buf.value)
                verify_nested_descriptor(home)

            home = fixture_layout(f"nested-descriptor-foreign-title-{i}", layout)
            claim = home / f".brerun-return-{DONOR:016x}-0"
            nested_descriptor()
            write(CONTENT / descriptor_native, make_npdm(game_title, 0x400000))
            write(CONTENT / descriptor_flow, make_npdm(0x040000000000A000, 0x300000))
            cut_recovery(home, claim, True)
            assert_conflict_retry_keeps_everything()

    sdk = Path("exefs/sdk")
    sdk_original = sdk.with_name("sdk.nx2")
    sdk_home = Path("ngc-sdk.nso")
    subsdk = Path("exefs/subsdk9")
    stub = subsdk.with_name("subsdk9.stub")
    stub_original = subsdk.with_name("subsdk9.stub.nx2")
    srs_marker = Path("exefs/main.npdm.srs.00000020")
    sdk_patch_bytes = b"working name-filter sdk"
    sdk_original_bytes = b"game's original sdk"
    working_subsdk_bytes = b"working or user-supplied subsdk9"

    def retained_stand_in(path):
        return Path(f".retained-stand-in-{path.name}")

    def stand_in_fixture(case, layout, duplicate=False):
        home = fixture_layout(case, layout)
        claim = home / f".brerun-return-{DONOR:016x}-0"
        write(CONTENT / sdk, sdk_patch_bytes)
        write(CONTENT / sdk_original, sdk_original_bytes)
        write(CONTENT / subsdk, working_subsdk_bytes)
        write(CONTENT / stub_original, b"")
        write(CONTENT / srs_marker, b"")
        if duplicate:
            write(home / sdk_home, sdk_patch_bytes)
        return home, claim

    def verify_returned_stand_in(home, claim, duplicate):
        verify(home)
        verify_layout_saves()
        assert (home / sdk).read_bytes() == sdk_original_bytes
        assert (home / sdk_home).read_bytes() == sdk_patch_bytes
        assert (home / stub).read_bytes() == b""
        for path in (sdk_original, subsdk, stub_original, srs_marker):
            assert not (home / path).exists()
        assert (claim / retained_stand_in(subsdk)).read_bytes() == working_subsdk_bytes
        assert (claim / retained_stand_in(srs_marker)).read_bytes() == b""
        duplicate_sdk = claim / retained_stand_in(sdk)
        if duplicate:
            assert duplicate_sdk.read_bytes() == sdk_patch_bytes
        else:
            assert not duplicate_sdk.exists()

    def check_stand_in_collisions():
        for i, layout in enumerate(layouts):
            for label, to, original, original_bytes, duplicate in (
                ("home-sdk", sdk_home, sdk, sdk_patch_bytes, False),
                ("active-sdk", sdk, sdk_original, sdk_original_bytes, False),
                ("restored-stub", stub, stub_original, b"", False),
                ("retain-stub", retained_stand_in(subsdk), subsdk, working_subsdk_bytes, False),
                ("retain-duplicate-sdk", retained_stand_in(sdk), sdk, sdk_patch_bytes, True),
                ("retain-srs", retained_stand_in(srs_marker), srs_marker, b"", False),
            ):
                home, claim = stand_in_fixture(f"stand-in-collision-{i}-{label}", layout, duplicate)
                destination = (home if label == "home-sdk" else claim) / to
                destination_bytes = os.fsencode(destination)
                lib.collide_at(destination_bytes, False)
                assert not begin(home, restore=orphan_stand_in) and lib.rename_collisions() == 1, (label, buf.value)
                assert destination.read_bytes() == foreign_bytes
                assert (claim / original).read_bytes() == original_bytes
                assert JOURNAL.exists() and HELD.exists() and not (home / "exefs").exists()
                assert not list(claim.glob(".brerun-return-part-0-*"))
                verify_layout_saves()
                destination.unlink()  # Remove only the competing file inserted by the fixture.
                assert resume(restore=orphan_stand_in), (label, buf.value)
                verify_returned_stand_in(home, claim, duplicate)

            # A different cached name filter cannot be treated as an identical copy.
            home, claim = stand_in_fixture(f"stand-in-home-conflict-{i}", layout)
            write(home / sdk_home, foreign_bytes)
            assert not begin(home, restore=orphan_stand_in) and JOURNAL.exists(), buf.value
            before = state_hashes()
            assert not resume(restore=orphan_stand_in) and state_hashes() == before
            assert (claim / sdk).read_bytes() == sdk_patch_bytes
            assert (home / sdk_home).read_bytes() == foreign_bytes
            (home / sdk_home).unlink()
            assert resume(restore=orphan_stand_in), buf.value
            verify_returned_stand_in(home, claim, False)

    def check_stand_in_rename_cuts():
        for i, layout in enumerate(layouts):
            for label, source, target, duplicate in (
                ("home-sdk", sdk, sdk_home, False),
                ("active-sdk", sdk_original, sdk, False),
                ("retained-sdk", sdk, retained_stand_in(sdk), True),
                ("retained-subslot", subsdk, retained_stand_in(subsdk), False),
                ("restored-subslot", stub_original, stub, False),
                ("retained-srs", srs_marker, retained_stand_in(srs_marker), False),
            ):
                for after in (False, True):
                    home, claim = stand_in_fixture(f"stand-in-cut-{i}-{label}-{after}", layout, duplicate)
                    destination = (home if label == "home-sdk" else claim) / target
                    cut_recovery(home, destination, after, orphan_stand_in, source=claim / source)
                    assert destination.exists() == after and (claim / source).exists() != after
                    assert JOURNAL.exists() and HELD.exists() and not (home / "exefs").exists()
                    assert not list(claim.glob(".brerun-return-part-0-*"))
                    assert resume(restore=orphan_stand_in), (label, after, buf.value)
                    verify_returned_stand_in(home, claim, duplicate)

    def check_stand_in_sync_failure():
        for i, layout in enumerate(layouts):
            for label, original, destination, file_bytes in (
                ("cached-sdk", sdk, sdk_home, sdk_patch_bytes),
                ("retained-subslot", subsdk, retained_stand_in(subsdk), working_subsdk_bytes),
            ):
                home, claim = stand_in_fixture(f"stand-in-sync-{i}-{label}", layout)
                cut_recovery(home, claim, True)
                parent = home if label == "cached-sdk" else claim
                parent_bytes, original_bytes = map(os.fsencode, (parent, claim / original))
                lib.fail_sync_at(parent_bytes, False, original_bytes)
                assert not resume(restore=orphan_stand_in) and lib.sync_fault_count() == 1, (label, buf.value)
                assert (parent / destination).read_bytes() == file_bytes and not (claim / original).exists()
                assert JOURNAL.exists() and not list(claim.glob(".brerun-return-part-0-*"))
                assert resume(restore=orphan_stand_in), (label, buf.value)
                verify_returned_stand_in(home, claim, False)

    def check_stacked_language_stand_in():
        language_original = sdk.with_name("sdk.brerun-original")
        language_patched = b"language modification to the name-filter SDK"
        for i, layout in enumerate(layouts):
            for label, src, dst in (("language", language_original, sdk), ("stand-in", sdk, sdk_home)):
                for after in (False, True):
                    home, claim = stand_in_fixture(f"stacked-language-{i}-{label}-{after}", layout)
                    write(CONTENT / language_original, sdk_patch_bytes)
                    write(CONTENT / sdk, language_patched)
                    target = (home if label == "stand-in" else claim) / dst
                    cut_recovery(home, target, after, orphan_stand_in, source=claim / src)
                    assert JOURNAL.exists() and not (home / "exefs").exists()
                    assert (claim / ".retained-language-sdk").read_bytes() == language_patched
                    assert resume(restore=orphan_stand_in), (label, after, buf.value)
                    verify_returned_stand_in(home, claim, False)
                    assert not (home / language_original).exists() and not (claim / language_original).exists()
                    assert (claim / ".retained-language-sdk").read_bytes() == language_patched

    def check_normal_stand_in_collisions():
        for i, layout in enumerate(layouts):
            for label, to, original, data in (
                ("home-sdk", sdk_home, sdk, sdk_patch_bytes),
                ("active-sdk", sdk, sdk_original, sdk_original_bytes),
                ("restored-stub", stub, stub_original, b""),
            ):
                home, _ = stand_in_fixture(f"normal-stand-in-collision-{i}-{label}", layout)
                exefs_bytes, home_bytes = os.fsencode(CONTENT / "exefs"), os.fsencode(home)
                destination = (home if label == "home-sdk" else CONTENT) / to
                destination_bytes = os.fsencode(destination)
                lib.collide_at(destination_bytes, False)
                assert not normal_stand_in(exefs_bytes, home_bytes) and lib.rename_collisions() == 1
                assert destination.read_bytes() == foreign_bytes and (CONTENT / original).read_bytes() == data
                destination.unlink()
                assert normal_stand_in(exefs_bytes, home_bytes)
                assert (CONTENT / sdk).read_bytes() == sdk_original_bytes
                assert (home / sdk_home).read_bytes() == sdk_patch_bytes
                assert (CONTENT / stub).read_bytes() == b""
                for path in (sdk_original, subsdk, stub_original, srs_marker):
                    assert not (CONTENT / path).exists()
                assert HELD.exists() and not JOURNAL.exists()
                verify_layout_saves()

    def check_replaced_journal_is_preserved():
        for i, layout in enumerate(layouts):
            home = fixture_layout(f"rename-replaced-journal-{i}", layout)
            cut_recovery(home, CONTENT, False)
            raw = JOURNAL.read_bytes()
            foreign = Record.from_buffer_copy(raw)
            foreign.serial += 1
            replacement = JOURNAL.with_name("external-journal")
            write(replacement, bytes(foreign))
            names = tuple(map(os.fsencode, (CONTENT, replacement, JOURNAL)))
            lib.replace_record_after(*names)
            assert not resume(), buf.value
            assert not HELD.exists() and not replacement.exists()
            assert (CONTENT / "romfs.bin").read_bytes() == b"donor-mod"
            assert (home / "romfs.bin").read_bytes() == b"image"
            assert JOURNAL.read_bytes() == bytes(foreign)
            assert_conflict_retry_keeps_everything()
            JOURNAL.write_bytes(raw)
            assert resume(), buf.value
            verify(home)
            verify_layout_saves()

    def check_returned_donor_needs_full_claim():
        for i, layout in enumerate(layouts):
            home = fixture_layout(f"rename-donor-premature-{i}", layout)
            cut_recovery(home, home / "romfs.bin", False)
            HELD.rename(CONTENT)
            assert_conflict_retry_keeps_everything()
            assert (CONTENT / "romfs.bin").read_bytes() == b"donor-mod"
            assert not (home / "romfs.bin").exists()
            CONTENT.rename(HELD)
            assert resume(), buf.value
            verify(home)
            verify_layout_saves()

    def check_ownership_proofs_follow_renames():
        for i, layout in enumerate(layouts):
            for role, after in (("guest", False), ("guest", True), ("donor", False), ("donor", True)):
                home = fixture_layout(f"proof-cut-{i}-{role}-{after}", layout)
                claim = home / f".brerun-return-{DONOR:016x}-0"
                cut_recovery(home, claim if role == "guest" else CONTENT, after)
                raw = JOURNAL.read_bytes()
                record = Record.from_buffer_copy(raw)
                assert len(raw) == C.sizeof(Record) and record.magic == b"NX2RET3" and record.nonce
                guest_root = CONTENT if role == "guest" and not after else claim
                donor_root = CONTENT if role == "donor" and after else HELD
                guest = ownership_marker(guest_root, "guest", record.nonce)
                donor = ownership_marker(donor_root, "donor", record.nonce)
                assert guest.read_bytes() == raw and donor.read_bytes() == raw
                assert not ownership_marker(claim if guest_root == CONTENT else CONTENT, "guest", record.nonce).exists()
                assert not ownership_marker(HELD if donor_root == CONTENT else CONTENT, "donor", record.nonce).exists()
                assert resume(), (role, after, buf.value)
                verify(home)
                verify_layout_saves()
                assert not ownership_marker(claim, "guest", record.nonce).exists()
                assert not ownership_marker(CONTENT, "donor", record.nonce).exists()

    def check_wrong_ownership_proofs():
        for i, layout in enumerate(layouts):
            for phase in ("claimed-guest", "returned-guest", "returned-donor"):
                home = fixture_layout(f"wrong-proof-{i}-{phase}", layout)
                claim = home / f".brerun-return-{DONOR:016x}-0"
                cut_recovery(home, claim if phase == "claimed-guest" else CONTENT, True)
                raw = JOURNAL.read_bytes()
                record = Record.from_buffer_copy(raw)
                role = "donor" if phase == "returned-donor" else "guest"
                root = CONTENT if role == "donor" else claim
                proof = ownership_marker(root, role, record.nonce)
                assert proof.read_bytes() == raw

                proof.unlink()
                assert_conflict_retry_keeps_everything()
                foreign = Record.from_buffer_copy(raw)
                foreign.nonce ^= 0x8000000000000000
                if not foreign.nonce:
                    foreign.nonce = 1
                write(proof, bytes(foreign))
                assert_conflict_retry_keeps_everything()
                assert proof.read_bytes() == bytes(foreign)

                wrong_role = ownership_marker(root, "donor" if role == "guest" else "guest", record.nonce)
                proof.unlink()
                write(wrong_role, raw)
                assert_conflict_retry_keeps_everything()
                assert wrong_role.read_bytes() == raw
                write(proof, raw)
                assert resume(), (phase, buf.value)
                verify(home)
                verify_layout_saves()
                assert not ownership_marker(claim, "guest", record.nonce).exists()
                assert not ownership_marker(CONTENT, "donor", record.nonce).exists()
                assert wrong_role.read_bytes() == raw

    def check_no_ownership_on_replacement():
        for i, layout in enumerate(layouts):
            for role, source in (("guest", CONTENT), ("donor", HELD)):
                home = fixture_layout(f"foreign-source-{i}-{role}", layout)
                cut_recovery(home, JOURNAL, True)
                raw = JOURNAL.read_bytes()
                record = Record.from_buffer_copy(raw)
                proof = ownership_marker(source, role, record.nonce)
                assert proof.read_bytes() == raw
                held_by_fixture = source.with_name(source.name + ".original-for-test")
                source.rename(held_by_fixture)
                shutil.copytree(held_by_fixture, source, ignore=shutil.ignore_patterns(proof.name))

                assert not proof.exists()
                assert_conflict_retry_keeps_everything()
                assert JOURNAL.read_bytes() == raw
                assert not (home / "exefs").exists() and not (home / "romfs.bin").exists()
                shutil.rmtree(source)
                held_by_fixture.rename(source)
                assert resume(), (role, buf.value)
                verify(home)
                verify_layout_saves()

    def check_legacy_return_records():
        for i, layout in enumerate(layouts):
            for progress in ("unclaimed", "partially-moved", "donor-returned"):
                home = fixture_layout(f"legacy-record-{i}-{progress}", layout)
                record = LegacyRecord(magic=b"NX2RET1", home=os.fsencode(home), donor=DONOR,
                                      mask=(1 << 0) | (1 << 2), kept=1)
                raw = bytes(record)
                assert len(raw) == 800
                write(JOURNAL, raw)
                claim = home / f".brerun-return-{DONOR:016x}-0"
                if progress != "unclaimed":
                    CONTENT.rename(claim)
                    (claim / "exefs").rename(home / "exefs")
                if progress == "donor-returned":
                    (claim / "romfs.bin").rename(home / "romfs.bin")
                    HELD.rename(CONTENT)
                assert not list(Path("sdmc:").rglob(".brerun-return-guest-*"))
                assert not list(Path("sdmc:").rglob(".brerun-return-donor-*"))
                assert resume(), (progress, buf.value)
                verify(home)
                verify_layout_saves()

    def check_v2_return_records():
        for i, layout in enumerate(layouts):
            for progress in ("unclaimed", "partially-moved", "donor-returned"):
                home = fixture_layout(f"v2-record-{i}-{progress}", layout)
                record = Record(magic=b"NX2RET2", home=os.fsencode(home), donor=DONOR,
                                mask=(1 << 0) | (1 << 2), kept=1, nonce=0xabcd0123456789ef)
                raw = bytes(record)
                guest = ownership_marker(CONTENT, "guest", record.nonce)
                donor = ownership_marker(HELD, "donor", record.nonce)
                write(guest, raw)
                write(donor, raw)
                write(JOURNAL, raw)
                claim = home / f".brerun-return-{DONOR:016x}-0"
                if progress != "unclaimed":
                    CONTENT.rename(claim)
                    (claim / "exefs").rename(home / "exefs")
                if progress == "donor-returned":
                    (claim / "romfs.bin").rename(home / "romfs.bin")
                    HELD.rename(CONTENT)
                assert resume(), (progress, buf.value)
                verify(home)
                verify_layout_saves()
                assert not list(Path("sdmc:").rglob(".brerun-return-part-*"))
                assert not list(Path("sdmc:").rglob(".brerun-return-guest-*"))
                assert not list(Path("sdmc:").rglob(".brerun-return-donor-*"))

    def assert_part_record(proof, raw, index):
        stored = proof.read_bytes()
        assert len(stored) == C.sizeof(PartRecord)
        part = PartRecord.from_buffer_copy(stored)
        assert bytes(part.operation) == raw and part.index == index and any(part.digest)
        return stored

    def check_moved_payloads():
        parts = ("exefs", "exefs.nsp", "romfs.bin", "romfs", "romfs.whole", "romfs.layer.bin")
        for i, layout in enumerate(layouts):
            for index, leaf in enumerate(parts):
                home = fixture_layout(f"payload-moved-{i}-{index}", layout)
                # "romfs.bin" can be a split-image directory on FAT32.
                image = CONTENT / "romfs.bin"
                image.unlink()
                write(image / "0", b"image")
                write(image / "1", b"tail")
                write(CONTENT / "exefs.nsp", b"package")
                write(CONTENT / "romfs" / "overlay", b"loose files")
                write(CONTENT / "romfs.whole", b"wh")
                write(CONTENT / "romfs.layer.bin", b"layer")
                for directory in ("exefs", "romfs"):
                    (CONTENT / directory / "empty").mkdir()

                claim = home / f".brerun-return-{DONOR:016x}-0"
                destination = home / ("romfs-left-in-place" if leaf == "romfs" else leaf)
                cut_recovery(home, destination, True)
                assert not (claim / leaf).exists() and destination.exists() and HELD.exists()
                raw = JOURNAL.read_bytes()
                nonce = Record.from_buffer_copy(raw).nonce
                proof = part_marker(claim, index, nonce)
                proof_raw = assert_part_record(proof, raw, index)
                proof.unlink()
                assert_conflict_retry_keeps_everything()
                write(proof, proof_raw[:-1])
                assert_conflict_retry_keeps_everything()
                write(proof, proof_raw[:-1] + bytes([proof_raw[-1] ^ 1]))
                assert_conflict_retry_keeps_everything()
                wrong_part = PartRecord.from_buffer_copy(proof_raw)
                wrong_part.index = (index + 1) % len(parts)
                write(proof, bytes(wrong_part))
                assert_conflict_retry_keeps_everything()
                write(proof, proof_raw)

                # Absence and externally occupied paths are both ambiguous on replay.
                aside = Path("original-payload")
                destination.rename(aside)
                assert_conflict_retry_keeps_everything()
                if aside.is_dir():
                    write(destination, b"wrong type")
                    assert_conflict_retry_keeps_everything()
                    destination.unlink()
                    shutil.copytree(aside, destination)
                    payload = next(p for p in destination.rglob("*") if p.is_file())
                    empty = destination / "empty"
                    if empty.is_dir():
                        empty.rmdir()
                        assert_conflict_retry_keeps_everything()
                        empty.mkdir()
                else:
                    destination.mkdir()
                    assert_conflict_retry_keeps_everything()
                    destination.rmdir()
                    shutil.copy2(aside, destination)
                    payload = destination
                original = payload.read_bytes()
                times = payload.stat()
                payload.write_bytes(bytes([original[0] ^ 1]) + original[1:])
                os.utime(payload, ns=(times.st_atime_ns, times.st_mtime_ns))
                assert_conflict_retry_keeps_everything()
                if destination.is_dir():
                    shutil.rmtree(destination)
                else:
                    destination.unlink()
                aside.rename(destination)
                assert resume(), (leaf, buf.value)
                verify(home, home / "romfs.bin" / "0")
                verify_layout_saves()
                assert (home / "romfs.bin" / "1").read_bytes() == b"tail"
                assert (home / "romfs-left-in-place" / "empty").is_dir()
                assert not list(claim.glob(".brerun-return-part-*"))

    def check_borrowed_moved_image():
        fixture("borrowed-image-proof", PREP)
        write(PREP / "info.txt", b"title_id=0100000000008000\nborrow_romfs=1\n")
        CACHE.mkdir(parents=True)
        write(CONTENT / "nx2.ini", b"[romfs]\nimage = /Games/One.nxbrerun/romfs.bin\n")
        assert lib.iz_return_choices(DONOR)
        destination = CACHE / "romfs.bin"
        cut_recovery(PREP, destination, True)
        raw = JOURNAL.read_bytes()
        record = Record.from_buffer_copy(raw)
        assert os.fsdecode(record.image) == str(destination)
        claim = PREP / f".brerun-return-{DONOR:016x}-0"
        assert_part_record(part_marker(claim, 2, record.nonce), raw, 2)
        destination.write_bytes(b"other")
        assert_conflict_retry_keeps_everything()
        destination.write_bytes(b"image")
        assert resume(), buf.value
        verify(PREP, destination)

    def check_payload_before_rename_and_sync():
        for i, layout in enumerate(layouts):
            home = fixture_layout(f"payload-source-{i}", layout)
            claim = home / f".brerun-return-{DONOR:016x}-0"
            source, destination = claim / "romfs.bin", home / "romfs.bin"
            cut_recovery(home, destination, False)
            raw = JOURNAL.read_bytes()
            nonce = Record.from_buffer_copy(raw).nonce
            assert_part_record(part_marker(claim, 2, nonce), raw, 2)
            assert source.is_file() and not destination.exists()
            source.write_bytes(b"other")
            assert_conflict_retry_keeps_everything()
            source.write_bytes(b"image")
            assert resume(), buf.value
            verify(home)
            verify_layout_saves()

            home = fixture_layout(f"payload-fsync-{i}", layout)
            claim = home / f".brerun-return-{DONOR:016x}-0"
            target = claim / ".brerun-return-part-2-"
            lib.fail_sync_at(os.fsencode(target), True, None)
            assert not begin(home) and lib.sync_fault_count() == 1
            raw = JOURNAL.read_bytes()
            nonce = Record.from_buffer_copy(raw).nonce
            assert_part_record(part_marker(claim, 0, nonce), raw, 0)
            assert not part_marker(claim, 2, nonce).exists()
            assert (claim / "romfs.bin").read_bytes() == b"image" and not (home / "romfs.bin").exists()
            assert HELD.is_dir() and not CONTENT.exists()
            assert resume(), buf.value
            verify(home)
            verify_layout_saves()

    def check_sealed_exefs_callback():
        fixture("payload-normalized")
        calls = Path("exe-cleanup-count")
        def normalize(path, _):
            # A second call would change the bytes sealed at the first return attempt.
            with calls.open("ab") as log:
                log.write(b"x")
            (Path(os.fsdecode(path)) / "main").write_bytes(b"guest" if calls.stat().st_size == 1 else b"again")
            return True

        restore = type(cleaner)(normalize)
        claim = HOME / f".brerun-return-{DONOR:016x}-0"
        write(CONTENT / "exefs" / "main", b"prior")
        cut_recovery(HOME, HOME / "exefs", False, restore)
        raw = JOURNAL.read_bytes()
        record = Record.from_buffer_copy(raw)
        assert_part_record(part_marker(claim, 0, record.nonce), raw, 0)
        assert (claim / "exefs" / "main").read_bytes() == b"guest" and calls.read_bytes() == b"x"
        assert resume(restore), buf.value
        verify(HOME)
        assert calls.read_bytes() == b"x"

    def check_ownership_proof_flush_failures():
        for i, layout in enumerate(layouts):
            for role, source in (("guest", CONTENT), ("donor", HELD)):
                home = fixture_layout(f"proof-flush-{i}-{role}", layout)
                before = state_hashes()
                target = os.fsencode(source / f".brerun-return-{role}-")
                lib.fail_sync_at(target, True, None)
                assert not begin(home) and lib.sync_fault_count() == 1
                assert not JOURNAL.exists()
                assert not (home / "exefs").exists() and not (home / "romfs.bin").exists()
                after = state_hashes()
                assert all(p in after and after[p] == digest for p, digest in before.items())
                assert not [path for path in source.glob(f".brerun-return-{role}-*") if ".tmp-" not in path.name]
                assert begin(home), (role, buf.value)
                verify(home)
                verify_layout_saves()

    def check_durable_journal_cleanup():
        for i, layout in enumerate(layouts):
            home = fixture_layout(f"durable-record-{i}", layout)
            claim = home / f".brerun-return-{DONOR:016x}-0"
            cut_recovery(home, JOURNAL, True)
            raw = JOURNAL.read_bytes()
            record = Record.from_buffer_copy(raw)
            guest = ownership_marker(claim, "guest", record.nonce)
            donor = ownership_marker(CONTENT, "donor", record.nonce)
            journal_parent, journal_name = os.fsencode(JOURNAL.parent), os.fsencode(JOURNAL)
            before = state_hashes()

            lib.fail_sync_at(journal_parent, False, None)
            assert not resume() and lib.sync_fault_count() == 1
            assert state_hashes() == before and not claim.exists()

            destination = os.fsencode(home / "exefs")
            lib.fail_sync_at(destination, False, None)
            assert not resume() and lib.sync_fault_count() == 1
            assert JOURNAL.read_bytes() == raw and guest.read_bytes() == raw and donor.read_bytes() == raw
            assert (home / "romfs.bin").read_bytes() == b"image" and not HELD.exists()
            write(home / "exefs" / "main", b"other")
            assert_conflict_retry_keeps_everything()
            write(home / "exefs" / "main", b"guest")

            lib.fail_sync_at(journal_parent, False, journal_name)
            assert resume() and lib.sync_fault_count() == 1
            verify(home)
            verify_layout_saves()
            assert guest.read_bytes() == raw and donor.read_bytes() == raw

            # Model the unsynced journal directory entry reappearing after a restart.
            write(JOURNAL, raw)
            assert resume(), buf.value
            verify(home)
            verify_layout_saves()
            assert not guest.exists() and not donor.exists()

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

        for i, stop in enumerate((b"/exefs",b"/Example/romfs.bin",b"exact:"+os.fsencode(CONTENT),b"unlink:"+os.fsencode(JOURNAL))):
            fixture("interrupt"+str(i))
            lib.fail_at(stop)
            assert not begin(HOME) and JOURNAL.exists(), (stop,buf.value)
            assert resume(), (stop,buf.value)
            verify(HOME)
        check_live_start()
        check_live_between_probes()
        check_live_after_cuts()
        check_invalid_live_journals()
        check_journal_publication_collision()
        check_claim_collision()
        check_content_and_donor_collisions()
        check_descriptor_collisions()
        check_nested_descriptor_cuts()
        check_descriptor_flush_failures()
        check_flow_descriptor_without_backup()
        check_v175_descriptor_marker_prefix()
        check_nested_descriptor_preflight()
        check_stand_in_collisions()
        check_stand_in_rename_cuts()
        check_stand_in_sync_failure()
        check_stacked_language_stand_in()
        check_normal_stand_in_collisions()
        check_replaced_journal_is_preserved()
        check_returned_donor_needs_full_claim()
        check_ownership_proofs_follow_renames()
        check_wrong_ownership_proofs()
        check_no_ownership_on_replacement()
        check_legacy_return_records()
        check_v2_return_records()
        check_ownership_proof_flush_failures()
        check_durable_journal_cleanup()
        check_moved_payloads()
        check_borrowed_moved_image()
        check_payload_before_rename_and_sync()
        check_sealed_exefs_callback()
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
        print("PASS no-replace file return: both layouts, journal and temporary files, claim, resources, descriptors, donor directory, replaced record and safe retry")
        print("PASS owned file return: both layouts, proof cuts, missing and foreign marks, replacement directories, v1/v2 recovery, ENOSPC and durable journal cleanup")
        print("PASS file return contents: all six parts, modified and missing proofs, same-size replacements, different types, empty folders, borrowed and overlaid paths, interruption before rename and ENOSPC")
        print("PASS nested descriptors: both layouts, all five renames, sync faults in both directories, v175 prefix, marker-only variants, preflight collisions and conflicting destination title")
        print("PASS stand-in recovery: both layouts, cached and original SDK plus stub collisions, retained working bytes, process cuts, parent sync faults and stacked language restoration")
    finally:
        os.chdir(previous)
