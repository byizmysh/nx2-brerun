"""Verify direct-loader save transfers with real interrupted staging and I/O faults."""

import os
from pathlib import Path
import selectors
import shutil
import subprocess
from tempfile import TemporaryDirectory

repo = Path(__file__).resolve().parents[1]
uids = ("0123456789abcdef0123456789abcdef", "fedcba9876543210fedcba9876543210")
proof_name = ".brerun-import-publication"

runner = r'''
#include "save_backup.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *fault, *destination;
static char parent[PATH_MAX];
static bool triggered, confirmation, block_payload_writes;

int __real_open(const char *, int, ...);
int __wrap_open(const char *path, int flags, ...) {
    if (block_payload_writes && (flags & O_ACCMODE) != O_RDONLY && strstr(path, "/.import-save-lfs-")) {
        errno = ENOSPC;
        return -1;
    }
    if (!(flags & O_CREAT)) return __real_open(path, flags);
    va_list args;
    va_start(args, flags);
    const int mode = va_arg(args, int);
    va_end(args);
    return __real_open(path, flags, mode);
}

struct dirent *__real_readdir(DIR *);
struct dirent *__wrap_readdir(DIR *folder) {
    struct dirent *entry;
    do {
        entry = __real_readdir(folder);
        if (!entry || strcmp(fault, "omit") || strcmp(entry->d_name, "進行.dat")) break;
        triggered = true;
    } while (true);
    return entry;
}

int __real_renameat2(int, const char *, int, const char *, unsigned);
int __wrap_renameat2(int from, const char *old, int to, const char *path, unsigned flags) {
    const bool publishing = !strcmp(path, destination);
    if (publishing) assert(!confirmation);
    if (publishing && !strcmp(fault, "cut-prepublish")) _exit(86);
    if (publishing && !strcmp(fault, "pause-prepublish")) {
        triggered = true;
        puts("Ready to publish");
        assert(!fflush(stdout) && getchar() == '\n');
    }
    if (publishing && !strcmp(fault, "race")) {
        triggered = true;
        assert(!mkdir(path, 0700));
    }
    if (publishing && (!strcmp(fault, "race-identical") || !strcmp(fault, "no-copy-race"))) {
        char incoming[PATH_MAX];
        const int length = snprintf(incoming, sizeof incoming, "%s.incoming", destination);
        assert(length > 0 && (size_t)length < sizeof incoming);
        triggered = true;
        assert(!__real_renameat2(AT_FDCWD, incoming, to, path, flags));
    }
    const int result = __real_renameat2(from, old, to, path, flags);
    if (!result && publishing && !strcmp(fault, "cut-publish")) _exit(86);
    return result;
}

int __real_fsync(int);
int __wrap_fsync(int fd) {
    struct stat status;
    assert(!fstat(fd, &status));
    if (!triggered && S_ISREG(status.st_mode)) {
        if (!strcmp(fault, "full")) {
            triggered = true;
            errno = ENOSPC;
            return -1;
        }
        if (!strcmp(fault, "corrupt") && status.st_size) {
            triggered = true;
            assert(pwrite(fd, "*", 1, 0) == 1);
        }
        if (!strcmp(fault, "cut") && status.st_size) {
            assert(!__real_fsync(fd));
            _exit(86);
        }
        if (!strcmp(fault, "proof-flush") || !strcmp(fault, "cut-sealing")) {
            char handle[64], path[PATH_MAX];
            snprintf(handle, sizeof handle, "/proc/self/fd/%d", fd);
            const ssize_t length = readlink(handle, path, sizeof path - 1);
            assert(length >= 0);
            path[length] = 0;
            const char *leaf = strrchr(path, '/');
            if (leaf && !strcmp(leaf, "/.brerun-import-sealing")) {
                if (!strcmp(fault, "cut-sealing")) {
                    assert(!__real_fsync(fd));
                    _exit(86);
                }
                triggered = true;
                errno = EIO;
                return -1;
            }
        }
    }
    if (!triggered && S_ISDIR(status.st_mode)) {
        const bool published = !access(destination, F_OK);
        struct stat root;
        const bool at_parent = !stat(parent, &root) && root.st_dev == status.st_dev && root.st_ino == status.st_ino;
        if ((!published && !strcmp(fault, "pre-commit")) ||
            (published && at_parent && (!strcmp(fault, "post-commit") || !strcmp(fault, "confirm-commit")))) {
            triggered = true;
            errno = EIO;
            return -1;
        }
    }
    return __real_fsync(fd);
}

int main(int argc, char **argv) {
    assert(argc >= 5 && argc <= 12);
    fault = argv[1];
    destination = argv[3];
    const char *slash = strrchr(destination, '/');
    assert(slash && (size_t)(slash - destination) < sizeof parent);
    memcpy(parent, destination, (size_t)(slash - destination));
    char users[8][33] = {{0}};
    const size_t count = (size_t)argc - 4;
    for (size_t i = 0; i < count; ++i) {
        assert(strlen(argv[i + 4]) == 32);
        strcpy(users[i], argv[i + 4]);
    }
    if (!strcmp(fault, "pending")) {
        puts(iz_import_save_pending(argv[2], destination) ? "pending" : "clear");
        return 0;
    }
    confirmation = !strcmp(fault, "confirm") || !strcmp(fault, "confirm-commit");
    block_payload_writes = !strcmp(fault, "no-copy") || !strcmp(fault, "no-copy-race");
    const IzSaveBackupResult result = confirmation ? iz_confirm_import_save(argv[2], destination, users, count) :
                                                    iz_import_save_slot(argv[2], destination, users, count);
    if (strcmp(fault, "normal") && strcmp(fault, "confirm") && strcmp(fault, "no-copy")) assert(triggered);
    switch (result) {
        case IZ_SAVE_BACKUP_DONE: puts("done"); break;
        case IZ_SAVE_BACKUP_EMPTY: puts("empty"); break;
        case IZ_SAVE_BACKUP_ERROR: puts("error"); break;
        case IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED: puts("unconfirmed"); break;
        default: assert(false);
    }
}
'''


def tree(path):
    return {entry.relative_to(path).as_posix(): entry.read_bytes() if entry.is_file() else None
            for entry in path.rglob("*")}

def profile_identity(slot):
    result = {}
    for uid in uids:
        profile = slot / uid
        for entry in (profile, *profile.rglob("*")):
            status = entry.stat()
            result[entry.relative_to(slot)] = status.st_ino, status.st_mtime_ns
    return result


def fat32_card_roundtrip(card, layout, work, destination):
    if not shutil.which("mkfs.fat") or not shutil.which("mcopy"):
        return False
    image = work / "card-fat32.img"
    with image.open("wb") as stream:
        stream.truncate(64 * 1024 * 1024)
    subprocess.run(["mkfs.fat", "-F", "32", image], check=True, stdout=subprocess.DEVNULL)
    top = Path(layout).parts[0]
    subprocess.run(["mcopy", "-s", "-i", image, card / "sdmc:" / top, "::/"], check=True)
    sd = destination / "sdmc:"
    sd.mkdir(parents=True)
    subprocess.run(["mcopy", "-s", "-i", image, "::/" + top, sd], check=True)
    return True


def import_command(check, card, fault, source, slot, profiles):
    return [check, fault, source.relative_to(card), slot.relative_to(card), *profiles]


def run_import(check, card, fault, source, slot, profiles=uids, from_card=None):
    result = subprocess.run(import_command(check, card, fault, source, slot, profiles),
                            cwd=card if from_card is None else from_card, capture_output=True, text=True, timeout=5)
    if fault in ("cut", "cut-publish", "cut-prepublish", "cut-sealing"):
        assert result.returncode == 86, result
        return None
    assert result.returncode == 0, result
    return result.stdout.strip()


def exercise(check, card, layout):
    root = card / "sdmc:" / layout / "nup-0400000000010000"
    root.mkdir(parents=True)
    source = root / "save"
    (source / "chapter" / "empty dir").mkdir(parents=True)
    (source / "chapter" / "進行.dat").write_bytes(b"recognizable progress" * 8000)
    (source / "empty.dat").touch()
    (source / "meta.dat").write_bytes(b"current chapter")
    expected = tree(source)
    active = root / "save-lfs-1"
    active.mkdir()
    (active / "keep.dat").write_bytes(b"working slot")
    active_files = tree(active)
    legacy = root / "save-lfs-2.import-pending"
    legacy.mkdir()
    (legacy / "keep.dat").write_bytes(b"unowned prior partial")
    legacy_files = tree(legacy)

    def run(fault, number, original=source, profiles=uids, from_card=card):
        destination = root / f"save-lfs-{number}"
        return run_import(check, card, fault, original, destination, profiles, from_card)

    def retain_prepared(number):
        stage, = root.glob(f".import-save-lfs-{number}-*")
        assert set(p.name for p in stage.iterdir()) == {*uids, proof_name}
        assert all(tree(stage / uid) == expected for uid in uids)
        parked[stage] = tree(stage)

    target = root / "save-lfs-2"
    for fault in ("omit", "corrupt", "full", "proof-flush"):
        assert run(fault, 2) == "error"
        assert not target.exists() and not list(root.glob(".import-save-lfs-2-*")), fault
        assert tree(source) == expected

    for _ in range(2):
        run("cut", 2)
        assert not target.exists()
    parked = {entry: tree(entry) for entry in root.glob(".import-save-lfs-2-*")}
    assert len(parked) == 2 and all(any(data for data in files.values()) for files in parked.values())
    assert run("normal", 2) == "done"
    for uid in uids:
        assert tree(target / uid) == expected
    assert set(p.name for p in target.iterdir()) == set(uids)

    raced = root / "save-lfs-3"
    assert run("race", 3) == "error"
    assert raced.is_dir() and not tree(raced)
    assert run("normal", 3) == "error"
    assert run("pending", 3) == "clear" and run("confirm", 3) == "error"
    retain_prepared(3)

    uncertain = root / "save-lfs-4"
    assert run("post-commit", 4) == "unconfirmed"
    assert set(p.name for p in uncertain.iterdir()) == {*uids, proof_name}
    assert all(tree(uncertain / uid) == expected for uid in uids)
    pending, identities = tree(uncertain), profile_identity(uncertain)
    assert run("pending", 4) == "pending"
    assert run("normal", 4) == "error"
    another_source = root / "another-save"
    shutil.copytree(source, another_source)
    assert run("pending", 4, original=another_source) == "clear"
    assert run("confirm", 4, original=another_source) == "error"
    assert run("confirm", 4, profiles=uids[:1]) == "error"
    assert run("confirm", 4, profiles=(uids[0], uids[0])) == "error"
    stranger = "11111111111111111111111111111111"
    assert run("confirm", 4, profiles=(uids[0], stranger)) == "error"
    assert run("confirm-commit", 4) == "unconfirmed"
    assert run("pending", 4) == "pending"
    assert tree(uncertain) == pending and profile_identity(uncertain) == identities
    with TemporaryDirectory(prefix="brerun-import-fat32-") as temp:
        work = Path(temp)
        extracted = work / "extracted"
        if fat32_card_roundtrip(card, layout, work, extracted):
            copied_source = extracted / source.relative_to(card)
            copied_slot = extracted / uncertain.relative_to(card)
            copied_identities = profile_identity(copied_slot)
            assert tree(copied_source) == expected and tree(copied_slot) == pending
            assert run("pending", 4, from_card=extracted) == "pending"
            assert run("confirm", 4, from_card=extracted) == "done"
            assert run("pending", 4, from_card=extracted) == "clear"
            assert set(p.name for p in copied_slot.iterdir()) == set(uids)
            assert all(tree(copied_slot / uid) == expected for uid in uids)
            assert profile_identity(copied_slot) == copied_identities and tree(copied_source) == expected
            print(f"FAT32 {layout} round trip preserved the pending import and confirmed it at the same logical paths.")
    assert run("confirm", 4, profiles=uids[::-1]) == "done"
    assert run("pending", 4) == "clear" and run("confirm", 4) == "error"
    assert set(p.name for p in uncertain.iterdir()) == set(uids)
    assert all(tree(uncertain / uid) == expected for uid in uids)
    assert profile_identity(uncertain) == identities and tree(another_source) == expected

    assert run("pending", 5) == "clear" and run("confirm", 5) == "error"
    assert not (root / "save-lfs-5").exists()
    assert run("normal", 5, original=root / "missing") == "empty"
    empty = root / "empty"
    empty.mkdir()
    (empty / "empty dir").mkdir()
    assert run("normal", 5, original=empty) == "empty" and not (root / "save-lfs-5").exists()

    cut = root / "save-lfs-6"
    run("cut-publish", 6)
    assert run("pending", 6) == "pending"
    assert set(p.name for p in cut.iterdir()) == {*uids, proof_name}
    assert all(tree(cut / uid) == expected for uid in uids)
    source_file = source / "meta.dat"
    published_files = [cut / uid / source_file.name for uid in uids]
    original = source_file.read_bytes()
    changed = bytes([original[0] ^ 1]) + original[1:]
    published_files[1].write_bytes(changed)
    tampered = tree(cut)
    assert run("confirm", 6) == "error" and tree(cut) == tampered
    assert tree(source) == expected

    published_files[1].write_bytes(original)
    extra = cut / "keep.note"
    extra.write_bytes(b"unexpected file, preserve it")
    with_extra = tree(cut)
    assert run("confirm", 6) == "error" and tree(cut) == with_extra
    extra.unlink()
    pending = tree(cut)
    source_file.write_bytes(changed)
    changed_source = tree(source)
    assert run("confirm", 6) == "error" and tree(cut) == pending and tree(source) == changed_source
    for path in published_files:
        path.write_bytes(changed)
    tampered = tree(cut)
    assert run("confirm", 6) == "error" and tree(cut) == tampered and tree(source) == changed_source

    for path in (source_file, *published_files):
        path.write_bytes(original)
    identities = profile_identity(cut)
    assert run("confirm", 6) == "done" and run("pending", 6) == "clear"
    assert set(p.name for p in cut.iterdir()) == set(uids)
    assert all(tree(cut / uid) == expected for uid in uids) and profile_identity(cut) == identities

    foreign = root / "save-lfs-7"
    incoming = root / "save-lfs-7.incoming"
    for uid in uids:
        shutil.copytree(source, incoming / uid)
    identical, identities = tree(incoming), profile_identity(incoming)
    assert run("race-identical", 7) == "error"
    assert not incoming.exists() and tree(foreign) == identical
    assert run("pending", 7) == "clear" and run("confirm", 7) == "error"
    assert tree(foreign) == identical and profile_identity(foreign) == identities
    retain_prepared(7)

    disappeared = root / "save-lfs-8"
    assert run("post-commit", 8) == "unconfirmed" and run("pending", 8) == "pending"
    aside = root / "original-slot-8"
    before_move = tree(disappeared)
    disappeared.rename(aside)
    assert run("confirm", 8) == "error" and not disappeared.exists() and tree(aside) == before_move
    aside.rename(disappeared)
    assert run("confirm", 8) == "done"
    assert set(p.name for p in disappeared.iterdir()) == set(uids)
    assert all(tree(disappeared / uid) == expected for uid in uids)

    assert tree(source) == expected and tree(active) == active_files and tree(legacy) == legacy_files
    assert {entry: tree(entry) for entry in root.glob(".import-*")} == parked


def prepared_reuse(check, card, layout):
    root = card / "sdmc:" / layout / "nup-0400000000020000"
    source = root / "save"
    (source / "chapter" / "empty").mkdir(parents=True)
    (source / "chapter" / "進行.dat").write_bytes(b"progress fixture" * 8000)
    source_file = source / "meta.dat"
    source_file.write_bytes(b"original progress")
    expected = tree(source)

    def slot(number):
        return root / f"save-lfs-{number}"

    def run(fault, number, original=source, profiles=uids):
        return run_import(check, card, fault, original, slot(number), profiles)

    def stage_for(number):
        stage, = root.glob(f".import-save-lfs-{number}-*")
        assert not slot(number).exists()
        assert set(p.name for p in stage.iterdir()) == {*uids, proof_name}
        assert all(tree(stage / uid) == expected for uid in uids)
        return stage

    def prepare(number):
        run("cut-prepublish", number)
        return stage_for(number)

    def check_reused(number, stage, before, from_card=card):
        target = from_card / slot(number).relative_to(card)
        inode, profiles = before
        assert not stage.exists() and not list(target.parent.glob(f".import-save-lfs-{number}-*"))
        assert target.stat().st_ino == inode and profile_identity(target) == profiles
        assert set(p.name for p in target.iterdir()) == set(uids)
        assert all(tree(target / uid) == expected for uid in uids)

    stage = prepare(1)
    before = stage.stat().st_ino, profile_identity(stage)
    with TemporaryDirectory(prefix="brerun-staged-import-fat32-") as temp:
        work = Path(temp)
        extracted = work / "extracted"
        if fat32_card_roundtrip(card, layout, work, extracted):
            copied_source = extracted / source.relative_to(card)
            copied_stage = extracted / stage.relative_to(card)
            assert tree(copied_source) == expected and tree(copied_stage) == tree(stage)
            copied_before = copied_stage.stat().st_ino, profile_identity(copied_stage)
            assert run_import(check, card, "no-copy", source, slot(1), from_card=extracted) == "done"
            check_reused(1, copied_stage, copied_before, from_card=extracted)
            assert tree(copied_source) == expected
            print(f"FAT32 {layout} round trip reused a prepared import without writing payload files.")
    assert run("pending", 1) == "clear"
    assert run("no-copy", 1, profiles=uids[::-1]) == "done"
    check_reused(1, stage, before)

    stage = prepare(2)
    original = source_file.read_bytes()
    changed = bytes([original[0] ^ 1]) + original[1:]
    staged_files = [stage / uid / source_file.name for uid in uids]
    staged_files[1].write_bytes(changed)
    tampered = tree(stage)
    assert run("no-copy", 2) == "error" and not slot(2).exists() and tree(stage) == tampered
    staged_files[1].write_bytes(original)
    intact = tree(stage)
    source_file.write_bytes(changed)
    changed_source = tree(source)
    assert run("no-copy", 2) == "error" and not slot(2).exists() and tree(stage) == intact
    for path in staged_files:
        path.write_bytes(changed)
    tampered = tree(stage)
    assert run("no-copy", 2) == "error" and not slot(2).exists() and tree(stage) == tampered
    assert tree(source) == changed_source
    for path in (source_file, *staged_files):
        path.write_bytes(original)
    before = stage.stat().st_ino, profile_identity(stage)
    assert run("no-copy", 2) == "done"
    check_reused(2, stage, before)

    stage = prepare(3)
    intact = tree(stage)
    identical_source = root / "another-source"
    shutil.copytree(source, identical_source)
    assert run("no-copy", 3, original=identical_source) == "error"
    assert run("no-copy", 3, profiles=uids[:1]) == "error"
    replacement = (uids[0], "11111111111111111111111111111111")
    assert run("no-copy", 3, profiles=replacement) == "error"
    assert not slot(3).exists() and tree(stage) == intact
    assert run("normal", 3, profiles=replacement) == "done"
    assert set(p.name for p in slot(3).iterdir()) == set(replacement)
    assert all(tree(slot(3) / uid) == expected for uid in replacement)
    assert tree(stage) == intact and tree(identical_source) == expected

    stage = prepare(4)
    (stage / proof_name).unlink()  # A complete tree alone does not establish ownership.
    intact = tree(stage)
    assert run("no-copy", 4) == "error" and not slot(4).exists() and tree(stage) == intact
    assert run("normal", 4) == "done" and tree(stage) == intact
    assert all(tree(slot(4) / uid) == expected for uid in uids)

    stage = prepare(5)
    intact = tree(stage)
    incoming = root / "save-lfs-5.incoming"
    for uid in uids:
        shutil.copytree(source, incoming / uid)
    foreign, foreign_identity = tree(incoming), profile_identity(incoming)
    assert run("no-copy-race", 5) == "error"
    assert not incoming.exists() and tree(slot(5)) == foreign and profile_identity(slot(5)) == foreign_identity
    assert run("pending", 5) == "clear" and tree(stage) == intact
    aside = root / "foreign-slot-5"
    slot(5).rename(aside)
    before = stage.stat().st_ino, profile_identity(stage)
    assert run("no-copy", 5) == "done"
    check_reused(5, stage, before)
    assert tree(aside) == foreign and profile_identity(aside) == foreign_identity

    with subprocess.Popen(import_command(check, card, "pause-prepublish", source, slot(6), uids),
                          cwd=card, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as publisher:
        try:
            with selectors.DefaultSelector() as events:
                events.register(publisher.stdout, selectors.EVENT_READ)
                assert events.select(5) and publisher.stdout.readline().strip() == "Ready to publish"
            stage = stage_for(6)
            before = stage.stat().st_ino, profile_identity(stage)
            assert run("no-copy", 6) == "done"
            released, _ = publisher.communicate("\n", timeout=5)
            assert publisher.returncode == 0 and released.strip() in ("done", "error")
            check_reused(6, stage, before)
        finally:
            if publisher.poll() is None:
                publisher.kill()

    assert run("pre-commit", 7) == "error"
    stage = stage_for(7)
    before = stage.stat().st_ino, profile_identity(stage)
    assert run("no-copy", 7) == "done"
    check_reused(7, stage, before)

    run("cut-sealing", 8)
    private, = root.glob(".import-save-lfs-8-*")
    assert set(p.name for p in private.iterdir()) == {*uids, ".brerun-import-sealing"}
    assert all(tree(private / uid) == expected for uid in uids)
    intact = tree(private)
    assert run("no-copy", 8) == "error" and not slot(8).exists() and tree(private) == intact
    assert run("normal", 8) == "done" and tree(private) == intact
    assert all(tree(slot(8) / uid) == expected for uid in uids)
    assert tree(source) == expected


with TemporaryDirectory(prefix="brerun-direct-save-import-") as temp:
    work = Path(temp)
    (work / "runner.c").write_text(runner)
    check = work / "run"
    subprocess.run([os.environ.get("CC", "cc"), "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror",
                    "-ffunction-sections", "-fdata-sections", "-Isrc", str(work / "runner.c"),
                    "src/save_backup.c", "-Wl,--gc-sections", "-Wl,--wrap=readdir",
                    "-Wl,--wrap=fsync", "-Wl,--wrap=renameat2", "-Wl,--wrap=open", "-o", str(check), "-lcrypto"],
                   check=True, cwd=repo)
    for layout in ("switch/nx2-brerun", "iz2s/modules/nx2-brerun"):
        exercise(check, work, layout)
        prepared_reuse(check, work, layout)

print("Direct-loader save import preserved Unicode files, both account copies, the source and working slots in both layouts.")
print("Omitted entries, corruption, full card, process cuts, retry, a competing destination and proof/pre/post-commit faults passed.")
print("Confirmed a published import after repeated commit failures or a process cut without republishing, and refused changed or foreign data.")
print("Reused intact prepared imports with payload writes blocked; preserved unverified work and concurrent winners.")
