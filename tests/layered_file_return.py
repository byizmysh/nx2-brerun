#!/usr/bin/env python3
"""Exercise the actual FAT-style rename and recovery paths on an isolated directory."""
import ctypes as C
import hashlib
import os
from pathlib import Path
import shutil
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
#define _GNU_SOURCE
#include <assert.h>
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
int __real_renameat2(int,const char*,int,const char*,unsigned);
int __real_unlink(const char*);
int __real_fsync(int);
static const char *fault;
static const char *cut_rename;
static const char *collision;
static const char *replace_after, *replacement_file, *replacement_record;
static const char *sync_fault, *sync_wait_missing;
static bool cut_after_rename, collision_directory;
static bool sync_prefix;
static unsigned collisions, sync_faults;
static uint64_t first_program, following_program;
static unsigned probes;
void fail_at(const char *text) { fault=text; }
void cut_rename_at(const char *path, bool after) { cut_rename = path; cut_after_rename = after; }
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
    const bool cut = cut_rename && !strcmp(b, cut_rename);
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

def write(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)

class LegacyRecord(C.Structure):
    _fields_ = [("magic", C.c_char*8), ("home", C.c_char*256), ("image", C.c_char*512),
                ("donor",C.c_uint64), ("mask",C.c_uint32), ("kept",C.c_uint32),
                ("overlay",C.c_uint32), ("serial",C.c_uint32)]

class Record(LegacyRecord):
    _fields_ = [("nonce", C.c_uint64)]

assert C.sizeof(LegacyRecord) == 800 and C.sizeof(Record) == 808

with tempfile.TemporaryDirectory() as tmp:
    temp = Path(tmp)
    (temp/"shim.c").write_text(SHIM)
    libpath = temp/"test.so"
    subprocess.run(["cc","-Wall","-Wextra","-Werror","-fPIC","-shared","-fvisibility=hidden",
                    "-ffunction-sections","-fdata-sections","-Wl,--gc-sections","-Wl,--wrap=renameat2,--wrap=unlink,--wrap=fsync",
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
    lib.collide_at.argtypes = [C.c_char_p, C.c_bool]
    lib.collide_at.restype = None
    lib.rename_collisions.restype = C.c_uint
    lib.replace_record_after.argtypes = [C.c_char_p, C.c_char_p, C.c_char_p]
    lib.replace_record_after.restype = None
    lib.fail_sync_at.argtypes = [C.c_char_p, C.c_bool, C.c_char_p]
    lib.fail_sync_at.restype = None
    lib.sync_fault_count.restype = C.c_uint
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

    def ownership_marker(root, role, nonce):
        return root / f".brerun-return-{role}-{nonce:016x}"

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
            assert resume(), buf.value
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
                assert len(raw) == C.sizeof(Record) and record.magic == b"NX2RET2" and record.nonce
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
        check_replaced_journal_is_preserved()
        check_returned_donor_needs_full_claim()
        check_ownership_proofs_follow_renames()
        check_wrong_ownership_proofs()
        check_no_ownership_on_replacement()
        check_legacy_return_records()
        check_ownership_proof_flush_failures()
        check_durable_journal_cleanup()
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
        print("PASS owned file return: both layouts, proof cuts, missing and foreign marks, replacement directories, v1 recovery, ENOSPC and durable journal cleanup")
    finally:
        os.chdir(previous)
