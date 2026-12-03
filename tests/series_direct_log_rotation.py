"""Exercise the generated runtime's content-bound log rotation under FAT-style faults."""
from pathlib import Path
import os
import subprocess as sp
import tempfile

source = Path(__file__).resolve().parents[1]
relink = Path(os.environ.get("NX2_RELINK_SOURCE", Path.home() / ".local/opt/nx2-relink-0.1.12"))

SHA = r'''
#define OPENSSL_SUPPRESS_DEPRECATED
#include <openssl/sha.h>
#define SHA256_HASH_SIZE SHA256_DIGEST_LENGTH
typedef SHA256_CTX Sha256Context;
static void sha256ContextCreate(Sha256Context *sha) { assert(SHA256_Init(sha)); }
static void sha256ContextUpdate(Sha256Context *sha, const void *bytes, size_t size) {
    assert(SHA256_Update(sha, bytes, size));
}
static void sha256ContextGetHash(Sha256Context *sha, void *result) { assert(SHA256_Final(result, sha)); }
static void sha256CalculateHash(void *result, const void *bytes, size_t size) {
    assert(SHA256(bytes, size, result) == result);
}
'''

HOST = r'''
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <linux/fs.h>
typedef uint64_t u64;
typedef struct { int unused; } FsFileSystem;
#define FS_MAX_PATH 0x301
#define R_SUCCEEDED(rc) (!(rc))
static char current[FS_MAX_PATH], previous[FS_MAX_PATH];
static unsigned moves, commits, unlinks;
static int receipt_fd = -1;
static bool at(const char *variable, unsigned event) {
    const char *point = getenv(variable);
    return point && event == strtoul(point, NULL, 10);
}
static const char *path_for(const char *name) {
    if (!strcmp(name, "log.txt")) return current;
    if (!strcmp(name, "log.prev.txt")) return previous;
    abort();
}
#define NX2_F(name) path_for(name)
static u64 randomGet64(void) {
    const char *value = getenv("TOKEN");
    return value ? strtoull(value, NULL, 10) : 1;
}
static FsFileSystem *fsdevGetDeviceFileSystem(const char *name) {
    static FsFileSystem sd;
    assert(!strcmp(name, "sdmc"));
    return &sd;
}
static int fsdevCommitDevice(const char *name) {
    assert(!strcmp(name, "sdmc"));
    ++commits;
    if (at("FAIL_COMMIT", commits)) { errno = EIO; return 1; }
    if (at("CUT_COMMIT", commits)) _exit(70);
    return 0;
}
static int fsFsRenameFile(FsFileSystem *sd, const char *from, const char *to) {
    assert(sd && *from == '/' && *to == '/');
    ++moves;
    if (at("FAIL_MOVE", moves) || at("FAIL_RESTORE", moves)) { errno = EIO; return 1; }
    char a[FS_MAX_PATH], b[FS_MAX_PATH];
    assert(snprintf(a, sizeof a, "sdmc:%s", from) < (int)sizeof a);
    assert(snprintf(b, sizeof b, "sdmc:%s", to) < (int)sizeof b);
    if (at("OCCUPY_MOVE", moves) || at("OCCUPY_IDENTICAL", moves)) {
        const char *foreign = at("OCCUPY_IDENTICAL", moves) ? "PREVIOUS TAIL\n" : "FOREIGN FILE!\n";
        const size_t size = strlen(foreign);
        int fd = open(b, O_WRONLY | O_CREAT | O_EXCL, 0600);
        assert(fd >= 0 && write(fd, foreign, size) == (ssize_t)size && !close(fd));
    }
    int result = renameat2(AT_FDCWD, a, AT_FDCWD, b, RENAME_NOREPLACE);
    if (result && errno == EEXIST && at("CUT_COLLISION", moves)) _exit(70);
    if (!result && at("CUT_MOVE", moves)) _exit(70);
    return result;
}
static int checked_unlink(const char *path) {
    if (at("FAIL_UNLINK", ++unlinks)) { errno = EIO; return -1; }
    return unlink(path);
}
static ssize_t checked_write(int fd, const void *bytes, size_t count) {
    receipt_fd = fd;
    if (getenv("FAIL_WRITE")) { errno = ENOSPC; return -1; }
    if (getenv("TORN_WRITE")) {
        assert(write(fd, bytes, count / 2) == (ssize_t)(count / 2));
        _exit(70);
    }
    if (getenv("SHORT_WRITE")) count /= 2;
    return write(fd, bytes, count);
}
static int checked_fsync(int fd) {
    assert(fd == receipt_fd);
    if (getenv("FAIL_FSYNC")) { errno = EIO; return -1; }
    return fsync(fd);
}
static int checked_close(int fd) {
    const int result = close(fd);
    if (fd == receipt_fd) {
        receipt_fd = -1;
        if (getenv("FAIL_CLOSE")) { errno = EIO; return -1; }
    }
    return result;
}
#define unlink checked_unlink
#define write checked_write
#define fsync checked_fsync
#define close checked_close
#include "log_rotation.inc"
int main(int argc, char **argv) {
    assert(argc == 2);
    assert(snprintf(current, sizeof current, "%s/log.txt", argv[1]) < (int)sizeof current);
    assert(snprintf(previous, sizeof previous, "%s/log.prev.txt", argv[1]) < (int)sizeof previous);
    printf("%d\n", iz_log_rotate());
}
'''

with tempfile.TemporaryDirectory(prefix="brerun-log-rotation-") as temp_name:
    temp = Path(temp_name)
    generated = temp / "runtime"
    sp.run(["python3", source / "adapt_runtime.py", relink, generated], check=True)
    log_source = (generated / "log.c").read_text()
    assert '#include "log_rotation.inc"' in log_source
    assert "const bool rotated = iz_log_rotate();" in log_source
    assert 'remove(NX2_F("log.prev.txt"));' not in log_source
    sha = temp / "switch/crypto/sha256.h"
    sha.parent.mkdir(parents=True)
    sha.write_text(SHA)
    (temp / "host.c").write_text(HOST)
    binary = temp / "host"
    sp.run(["cc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-no-pie",
            "-I", temp, "-I", generated, temp / "host.c", "-o", binary, "-lcrypto"], check=True)

    current_bytes = b"CURRENT TAIL\n"
    previous_bytes = b"PREVIOUS TAIL\n"
    foreign_bytes = b"FOREIGN FILE!\n"
    assert len(previous_bytes) == len(foreign_bytes)
    current, previous = "log.txt", "log.prev.txt"
    receipt = previous + ".rotate"
    staged = receipt + ".0000000000000001.new"
    held = receipt + ".0000000000000001.hold"
    legacy, owner = "log.prev.hold", "log.prev.hold.owner"

    for layout in ("switch/nx2-brerun", "iz2s/modules/nx2-brerun"):
        game_folder = f"sdmc:/{layout}/nup-0400486024dec000"

        def case(name, initial_current=current_bytes, initial_previous=previous_bytes):
            root = temp / f'{layout.split("/")[0]}-{name}'
            folder = root / game_folder
            folder.mkdir(parents=True)
            if initial_current is not None:
                (folder / current).write_bytes(initial_current)
            if initial_previous is not None:
                (folder / previous).write_bytes(initial_previous)
            return root, folder

        def run(root, **fault):
            seen = sp.run([binary, game_folder], cwd=root, capture_output=True, text=True,
                          env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0", "UBSAN_OPTIONS": "halt_on_error=1",
                               **{k: str(v) for k, v in fault.items()}})
            assert seen.returncode in (0, 70), (seen.returncode, seen.stderr)
            return 70 if seen.returncode == 70 else int(seen.stdout.strip())

        def value(folder, name):
            path = folder / name
            return path.read_bytes() if path.is_file() else None

        def canonical(folder, new, old):
            assert value(folder, current) == new and value(folder, previous) == old

        def completed(folder, old=current_bytes):
            canonical(folder, None, old)
            assert not (folder / receipt).exists() and not (folder / held).exists()

        for label, inactive in (("missing", None), ("empty", b"")):
            root, folder = case(label, initial_current=inactive)
            assert run(root) == 1
            canonical(folder, inactive, previous_bytes)
        for label, initial_previous in (("normal", previous_bytes), ("no-previous", None), ("empty-previous", b"")):
            root, folder = case(label, initial_previous=initial_previous)
            assert run(root) == 1
            completed(folder)
        root, folder = case("identical-normal", initial_current=previous_bytes)
        assert run(root) == 1
        completed(folder, old=previous_bytes)
        root, folder = case("no-previous-commit", initial_previous=None)
        assert run(root, FAIL_COMMIT=1) == 0
        assert current_bytes in (value(folder, current), value(folder, previous))

        for event, total in (("FAIL_MOVE", 3), ("FAIL_COMMIT", 5), ("CUT_MOVE", 3), ("CUT_COMMIT", 5),
                             ("FAIL_UNLINK", 2)):
            for point in range(1, total + 1):
                root, folder = case(f"{event}-{point}")
                assert run(root, **{event: point}) == (70 if event.startswith("CUT") else 0)
                assert current_bytes in (value(folder, current), value(folder, previous))
                if value(folder, previous) != current_bytes:
                    assert previous_bytes in (value(folder, previous), value(folder, held))
                assert run(root, TOKEN=2) == 1
                completed(folder)

        root, folder = case("failed-restore")
        assert run(root, FAIL_MOVE=3, FAIL_RESTORE=4) == 0
        canonical(folder, current_bytes, None)
        assert value(folder, held) == previous_bytes
        assert run(root, TOKEN=2) == 1
        completed(folder)

        for event in ("FAIL_WRITE", "SHORT_WRITE", "FAIL_FSYNC", "FAIL_CLOSE"):
            root, folder = case(event)
            assert run(root, **{event: 1}) == 0
            canonical(folder, current_bytes, previous_bytes)
            assert (not (folder / receipt).exists() and not (folder / held).exists()
                    and not (folder / staged).exists())
            assert run(root) == 1
            completed(folder)

        root, folder = case("torn-stage")
        assert run(root, TORN_WRITE=1) == 70
        before = value(folder, staged)
        assert before and len(before) < 128 and not (folder / receipt).exists()
        assert run(root) == 0  # Reusing the token also refuses to replace the torn private file.
        canonical(folder, current_bytes, previous_bytes)
        assert run(root, TOKEN=2) == 1 and value(folder, staged) == before
        completed(folder)

        for legacy_owner in (b"NX2-BRERUN-LOG-ROTATION-V1\n", b"NX2-BRE", b""):
            root, folder = case(f"legacy-{len(legacy_owner)}")
            (folder / legacy).write_bytes(foreign_bytes)
            (folder / owner).write_bytes(legacy_owner)
            assert run(root) == 1
            completed(folder)
            assert value(folder, legacy) == foreign_bytes and value(folder, owner) == legacy_owner
        root, folder = case("legacy-directory", initial_previous=None)
        (folder / legacy).mkdir()
        assert run(root) == 1 and (folder / legacy).is_dir()
        completed(folder)

        for point, destination in ((1, receipt), (2, held), (3, previous)):
            root, folder = case(f"occupied-{point}")
            assert run(root, OCCUPY_MOVE=point) == 0
            assert run(root, TOKEN=2) == 0
            assert value(folder, destination) == foreign_bytes
            assert previous_bytes in (value(folder, previous), value(folder, held))
            assert value(folder, current) == current_bytes

        root, folder = case("identical-collision-cut", initial_current=previous_bytes)
        assert run(root, OCCUPY_IDENTICAL=2, CUT_COLLISION=2) == 70
        canonical(folder, previous_bytes, previous_bytes)
        assert value(folder, held) == previous_bytes and (folder / receipt).is_file()
        assert run(root, TOKEN=2) == 1
        canonical(folder, None, previous_bytes)
        assert value(folder, held) == previous_bytes and not (folder / receipt).exists()

        root, folder = case("distinct-foreign-collision-cut", initial_current=previous_bytes)
        assert run(root, OCCUPY_MOVE=2, CUT_COLLISION=2) == 70
        assert run(root, TOKEN=2) == 0
        canonical(folder, previous_bytes, previous_bytes)
        assert value(folder, held) == foreign_bytes and (folder / receipt).is_file()

        root, folder = case("identical-cut-after-publication", initial_current=previous_bytes)
        assert run(root, CUT_MOVE=3) == 70
        canonical(folder, None, previous_bytes)
        assert value(folder, held) == previous_bytes and (folder / receipt).is_file()
        assert run(root, TOKEN=2) == 1
        canonical(folder, None, previous_bytes)
        assert value(folder, held) == previous_bytes and not (folder / receipt).exists()

        root, folder = case("altered-hold", initial_previous=b"a" * 70000)
        assert run(root, CUT_MOVE=2) == 70
        changed = b"a" * 69999 + b"b"
        (folder / held).write_bytes(changed)
        assert run(root, TOKEN=2) == 0
        canonical(folder, current_bytes, None)
        assert value(folder, held) == changed

        root, folder = case("altered-publication")
        assert run(root, CUT_MOVE=3) == 70
        changed = current_bytes[:-2] + b"!\n"
        assert len(changed) == len(current_bytes)
        (folder / previous).write_bytes(changed)
        assert run(root, TOKEN=2) == 0
        canonical(folder, None, changed)
        assert value(folder, held) == previous_bytes

        root, folder = case("torn-canonical")
        assert run(root, CUT_MOVE=2) == 70
        good = value(folder, receipt)
        for bad in (good[:19], good[:40] + bytes([good[40] ^ 1]) + good[41:], good + b"!"):
            (folder / receipt).write_bytes(bad)
            assert run(root, TOKEN=2) == 0
            assert value(folder, receipt) == bad and value(folder, held) == previous_bytes
            canonical(folder, current_bytes, None)

    print("log rotation: complete receipts, legacy files, FAT collisions, cuts and data mismatches passed (both layouts)")
