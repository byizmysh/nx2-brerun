"""Verify direct-loader save transfers with real interrupted staging and I/O faults."""

import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

repo = Path(__file__).resolve().parents[1]
uids = ("0123456789abcdef0123456789abcdef", "fedcba9876543210fedcba9876543210")

runner = r'''
#include "save_backup.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *fault, *destination;
static bool triggered;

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
    if (!strcmp(fault, "race") && !strcmp(path, destination)) {
        triggered = true;
        assert(!mkdir(path, 0700));
    }
    return __real_renameat2(from, old, to, path, flags);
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
    }
    if (!triggered && S_ISDIR(status.st_mode)) {
        const bool published = !access(destination, F_OK);
        if ((!published && !strcmp(fault, "pre-commit")) ||
            (published && !strcmp(fault, "post-commit"))) {
            triggered = true;
            errno = EIO;
            return -1;
        }
    }
    return __real_fsync(fd);
}

int main(int argc, char **argv) {
    assert(argc == 4);
    fault = argv[1];
    destination = argv[3];
    const char users[][33] = {"0123456789abcdef0123456789abcdef",
                              "fedcba9876543210fedcba9876543210"};
    const IzSaveBackupResult result = iz_import_save_slot(argv[2], destination, users, 2);
    if (strcmp(fault, "normal")) assert(triggered);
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


def exercise(check, root):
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

    def run(fault, number, original=source):
        destination = root / f"save-lfs-{number}"
        result = subprocess.run([check, fault, original, destination], capture_output=True, text=True, timeout=5)
        if fault == "cut":
            assert result.returncode == 86, result
            return None
        assert result.returncode == 0, result
        return result.stdout.strip()

    target = root / "save-lfs-2"
    for fault in ("omit", "corrupt", "full", "pre-commit"):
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
    uncertain = root / "save-lfs-4"
    assert run("post-commit", 4) == "unconfirmed"
    assert set(p.name for p in uncertain.iterdir()) == set(uids)
    assert all(tree(uncertain / uid) == expected for uid in uids)
    assert run("normal", 4) == "error"
    assert all(tree(uncertain / uid) == expected for uid in uids)

    assert run("normal", 5, original=root / "missing") == "empty"
    empty = root / "empty"
    empty.mkdir()
    (empty / "empty dir").mkdir()
    assert run("normal", 5, original=empty) == "empty" and not (root / "save-lfs-5").exists()
    assert tree(source) == expected and tree(active) == active_files and tree(legacy) == legacy_files
    assert {entry: tree(entry) for entry in root.glob(".import-*")} == parked


with TemporaryDirectory(prefix="brerun-direct-save-import-") as temp:
    work = Path(temp)
    (work / "runner.c").write_text(runner)
    check = work / "run"
    subprocess.run([os.environ.get("CC", "cc"), "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror",
                    "-ffunction-sections", "-fdata-sections", "-Isrc", str(work / "runner.c"),
                    "src/save_backup.c", "-Wl,--gc-sections", "-Wl,--wrap=readdir",
                    "-Wl,--wrap=fsync", "-Wl,--wrap=renameat2", "-o", str(check)], check=True, cwd=repo)
    for layout in ("switch/nx2-brerun", "iz2s/modules/nx2-brerun"):
        exercise(check, work / ("sdmc:/" + layout) / "nup-0400000000010000")

print("Direct-loader save import preserved Unicode files, both account copies, the source and working slots in both layouts.")
print("Omitted entries, corruption, full card, two process cuts, retry, a competing destination and pre/post-commit faults passed.")
