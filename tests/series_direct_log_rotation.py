"""Exercise the generated direct-loader runtime log rotation on ordinary files."""
from pathlib import Path
import os
import subprocess as sp
import tempfile

source = Path(__file__).resolve().parents[1]
relink = Path(os.environ.get("NX2_RELINK_SOURCE", Path.home() / ".local/opt/nx2-relink-0.1.12"))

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
typedef struct { int unused; } FsFileSystem;
#define R_SUCCEEDED(rc) (!(rc))
static const char *names[] = {"log.txt", "log.prev.txt", "log.prev.hold", "log.prev.hold.owner"};
static char paths[4][512];
static unsigned moves, commits, unlinks;
static const char *path_for(const char *name) {
    for (unsigned i = 0; i < 4; ++i) if (!strcmp(name, names[i])) return paths[i];
    abort();
}
#define NX2_F(name) path_for(name)
static FsFileSystem *fsdevGetDeviceFileSystem(const char *name) {
    static FsFileSystem sd;
    assert(!strcmp(name, "sdmc"));
    return &sd;
}
static int fsdevCommitDevice(const char *name) {
    assert(!strcmp(name, "sdmc"));
    ++commits;
    const char *fault = getenv("FAIL_COMMIT");
    if (fault && commits == strtoul(fault, NULL, 10)) { errno = EIO; return 1; }
    const char *cut = getenv("CUT_COMMIT");
    if (cut && commits == strtoul(cut, NULL, 10)) _exit(70);
    return 0;
}
static int fsFsRenameFile(FsFileSystem *sd, const char *from, const char *to) {
    assert(sd && *from == '/' && *to == '/');
    ++moves;
    const char *fault = getenv("FAIL_MOVE");
    if (fault && moves == strtoul(fault, NULL, 10)) { errno = EIO; return 1; }
    const char *fault2 = getenv("FAIL_MOVE_2");
    if (fault2 && moves == strtoul(fault2, NULL, 10)) { errno = EIO; return 1; }
    char a[512], b[512];
    assert(snprintf(a, sizeof a, "sdmc:%s", from) < (int)sizeof a);
    assert(snprintf(b, sizeof b, "sdmc:%s", to) < (int)sizeof b);
    if (moves == 1 && getenv("RACE_HOLD")) {
        int fd = open(b, O_WRONLY | O_CREAT | O_EXCL, 0600);
        assert(fd >= 0 && write(fd, "FOREIGN HOLD\n", 13) == 13 && !close(fd));
    }
    int result = renameat2(AT_FDCWD, a, AT_FDCWD, b, RENAME_NOREPLACE);
    const char *cut = getenv("CUT_MOVE");
    if (!result && cut && moves == strtoul(cut, NULL, 10)) _exit(70);
    return result;
}
static int checked_unlink(const char *path) {
    ++unlinks;
    if (getenv("FAIL_UNLINK")) { errno = EIO; return -1; }
    return unlink(path);
}
static ssize_t checked_write(int fd, const void *bytes, size_t count) {
    if (getenv("FAIL_OWNER_WRITE")) { errno = EIO; return -1; }
    return write(fd, bytes, count);
}
#define unlink checked_unlink
#define write checked_write
#include "log_rotation.inc"
#undef unlink
#undef write
int main(int argc, char **argv) {
    assert(argc == 2);
    for (unsigned i = 0; i < 4; ++i)
        assert(snprintf(paths[i], sizeof paths[i], "%s/%s", argv[1], names[i]) < (int)sizeof paths[i]);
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
    (temp / "host.c").write_text(HOST)
    binary = temp / "host"
    sp.run(["cc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-no-pie", "-I", generated,
            temp / "host.c", "-o", binary], check=True)

    for layout in ("switch/nx2-brerun", "iz2s/modules/nx2-brerun"):
        game_folder = f"sdmc:/{layout}/nup-0400486024dec000"

        def case(name, current=b"CURRENT TAIL\n", previous=b"PREVIOUS TAIL\n", held=None):
            root = temp / f'{layout.split("/")[0]}-{name}'
            folder = root / game_folder
            folder.mkdir(parents=True)
            if current is not None: (folder / "log.txt").write_bytes(current)
            if previous is not None: (folder / "log.prev.txt").write_bytes(previous)
            if held is not None: (folder / "log.prev.hold").write_bytes(held)
            return root, folder

        def run(root, **fault):
            seen = sp.run([binary, game_folder], cwd=root, capture_output=True, text=True,
                          env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0", "UBSAN_OPTIONS": "halt_on_error=1",
                                  **{k: str(v) for k, v in fault.items()}})
            assert seen.returncode in (0, 70), (seen.returncode, seen.stderr)
            return seen.returncode, seen.stdout.strip()

        def value(folder, name):
            path = folder / name
            return path.read_bytes() if path.is_file() else None

        root, folder = case("missing-current", current=None)
        assert run(root) == (0, "1")
        assert value(folder, "log.prev.txt") == b"PREVIOUS TAIL\n"
        root, folder = case("empty-current", current=b"")
        assert run(root) == (0, "1")
        assert value(folder, "log.prev.txt") == b"PREVIOUS TAIL\n"
        root, folder = case("normal")
        assert run(root) == (0, "1")
        assert value(folder, "log.prev.txt") == b"CURRENT TAIL\n"
        assert value(folder, "log.prev.hold") is None
        root, folder = case("no-previous", previous=None)
        assert run(root) == (0, "1")
        assert value(folder, "log.prev.txt") == b"CURRENT TAIL\n"
        root, folder = case("no-previous-commit", previous=None)
        assert run(root, FAIL_COMMIT=1)[1] == "0"
        assert b"CURRENT TAIL\n" in (value(folder, "log.txt"), value(folder, "log.prev.txt"))

        for fault in ({"FAIL_MOVE": 1}, {"FAIL_COMMIT": 1}):
            root, folder = case("first-" + next(iter(fault)))
            assert run(root, **fault)[1] == "0"
            assert value(folder, "log.txt") == b"CURRENT TAIL\n"
            assert b"PREVIOUS TAIL\n" in (value(folder, "log.prev.txt"), value(folder, "log.prev.hold"))
            assert run(root)[1] == "1"
            assert value(folder, "log.prev.txt") == b"CURRENT TAIL\n"

        root, folder = case("second-move")
        assert run(root, FAIL_MOVE=2)[1] == "0"
        assert value(folder, "log.txt") == b"CURRENT TAIL\n"
        assert value(folder, "log.prev.txt") == b"PREVIOUS TAIL\n"
        root, folder = case("failed-restore")
        assert run(root, FAIL_MOVE=2, FAIL_MOVE_2=3)[1] == "0"
        assert value(folder, "log.prev.hold") == b"PREVIOUS TAIL\n"
        assert run(root)[1] == "0"
        assert value(folder, "log.prev.txt") == b"PREVIOUS TAIL\n"
        root, folder = case("second-commit")
        assert run(root, FAIL_COMMIT=3)[1] == "0"
        assert value(folder, "log.prev.txt") == b"CURRENT TAIL\n"
        assert value(folder, "log.prev.hold") == b"PREVIOUS TAIL\n"
        assert run(root)[1] == "1"
        assert value(folder, "log.prev.hold") is None
        root, folder = case("owner-commit")
        assert run(root, FAIL_COMMIT=2)[1] == "0"
        assert value(folder, "log.txt") == b"CURRENT TAIL\n"
        assert value(folder, "log.prev.txt") == b"PREVIOUS TAIL\n"
        assert run(root)[1] == "1"
        root, folder = case("retire-commit")
        assert run(root, FAIL_COMMIT=4)[1] == "0"
        assert value(folder, "log.prev.txt") == b"CURRENT TAIL\n"
        assert run(root)[1] == "1"
        root, folder = case("cut-first")
        assert run(root, CUT_MOVE=1)[0] == 70
        assert run(root)[1] == "0"
        assert value(folder, "log.prev.hold") == b"PREVIOUS TAIL\n"
        assert value(folder, "log.txt") == b"CURRENT TAIL\n"
        assert value(folder, "log.prev.hold.owner") is None
        root, folder = case("cut-after-proof")
        assert run(root, CUT_COMMIT=2)[0] == 70
        assert run(root)[1] == "0"
        assert value(folder, "log.prev.txt") == b"PREVIOUS TAIL\n"
        root, folder = case("cut-second")
        assert run(root, CUT_MOVE=2)[0] == 70
        assert run(root)[1] == "1"
        assert value(folder, "log.prev.txt") == b"CURRENT TAIL\n"
        assert value(folder, "log.prev.hold") is None
        root, folder = case("cleanup-fail")
        assert run(root, FAIL_UNLINK=1)[1] == "0"
        assert value(folder, "log.prev.txt") == b"CURRENT TAIL\n"
        assert value(folder, "log.prev.hold") == b"PREVIOUS TAIL\n"
        assert run(root)[1] == "1"
        root, folder = case("occupied-hold", held=b"OLDER TAIL\n")
        assert run(root)[1] == "0"
        assert value(folder, "log.txt") == b"CURRENT TAIL\n"
        assert value(folder, "log.prev.txt") == b"PREVIOUS TAIL\n"
        assert value(folder, "log.prev.hold") == b"OLDER TAIL\n"
        root, folder = case("occupied-hold-directory")
        (folder / "log.prev.hold").mkdir()
        assert run(root)[1] == "0"
        assert value(folder, "log.txt") == b"CURRENT TAIL\n"
        assert value(folder, "log.prev.txt") == b"PREVIOUS TAIL\n"
        assert (folder / "log.prev.hold").is_dir()
        root, folder = case("ftp-race")
        assert run(root, RACE_HOLD=1)[1] == "0"
        assert value(folder, "log.prev.hold") == b"FOREIGN HOLD\n"
        assert value(folder, "log.prev.hold.owner") is None
        assert run(root)[1] == "0"
        assert value(folder, "log.prev.hold") == b"FOREIGN HOLD\n"
        assert value(folder, "log.prev.txt") == b"PREVIOUS TAIL\n"
        root, folder = case("marker-write")
        assert run(root, FAIL_OWNER_WRITE=1)[1] == "0"
        assert value(folder, "log.prev.txt") == b"PREVIOUS TAIL\n"
        assert value(folder, "log.prev.hold") is None
        assert value(folder, "log.prev.hold.owner") is None
        assert run(root)[1] == "1"
    print("direct raw log rotation: missing/empty, FAT no-replace, faults and cuts passed in both SD layouts with ASan/UBSan")
