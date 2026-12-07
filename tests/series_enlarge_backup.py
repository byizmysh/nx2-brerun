"""Exercise the production donor-enlarge caller and backup gate under faults.

Host stubs model the Switch save and commit APIs. The stub digest detects byte
changes; the real SHA-256 tree code is covered separately by donor save tests.
"""

from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
source = (repo / "src/layered/upstream/lfs_run.c").read_text()
begin = source.index("static bool reserve_enlarge_backup(")
end = source.index("// The game's save size", begin)
helpers = source[begin:end]

runner = r'''
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
typedef uint64_t u64;
typedef int64_t s64;
typedef struct { u64 uid[2]; } AccountUid;
typedef struct { AccountUid uid; u64 save_data_id; } FsSaveDataInfo;
typedef struct { int unused; } FsFileSystem;
typedef struct { unsigned char digest[32]; } SaveContents;
typedef struct { int64_t data_size, journal_size; } FsSaveDataExtraData;
typedef struct { bool sdsaves, small; u64 donor, need, need_journal; } LfsPreview;
typedef int Result;
enum { SAVE_DIGEST_SIZE = 32 };
enum { FsSaveDataSpaceId_User = 0 };
#define R_FAILED(rc) ((rc) != 0)
static int copy_errors, commits, extensions;
static char *fault;
static const char *source_file = "source/progress.dat";
static FsFileSystem sd;
static FILE *log_file;
static FsSaveDataExtraData native_size = {.data_size = 0x4000, .journal_size = 0x4000};
#define SAVES_ROOT "sdmc:/nx2"

static void say(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
}
static u64 armGetSystemTick(void) { return UINT64_C(0x13572468); }
static int listed_path(const char *path) {
    struct stat st;
    if (!lstat(path, &st)) return 1;
    return errno == ENOENT ? 0 : -1;
}
static int save_directory(const char *path) {
    struct stat st;
    if (lstat(path, &st)) return errno == ENOENT ? 0 : -1;
    return S_ISDIR(st.st_mode) ? 1 : -1;
}
static bool open_verified_account_save(const FsSaveDataInfo *user, bool writable, FsFileSystem *fs) {
    (void)user; (void)writable; (void)fs;
    return strcmp(fault, "open") != 0;
}
static void fsFsClose(FsFileSystem *fs) { (void)fs; }
static void digest_file(const char *path, unsigned char digest[32]) {
    FILE *f = fopen(path, "rb");
    memset(digest, 0, 32);
    if (!f) { digest[0] = 255; return; }
    int byte; unsigned i = 0;
    while ((byte = fgetc(f)) != EOF) {
        digest[i % 32] = (unsigned char)((digest[i % 32] * 33u) ^ (unsigned)byte ^ i);
        ++i;
    }
    fclose(f);
}
static void copy_dir(FsFileSystem *fs, const char *from, const char *to, int depth, SaveContents *contents) {
    (void)fs; (void)from; (void)depth;
    char file[512]; snprintf(file, sizeof file, "%s/progress.dat", to);
    FILE *in = fopen(source_file, "rb"), *out = fopen(file, "wb");
    if (!in || !out) { copy_errors++; if (in) fclose(in); if (out) fclose(out); return; }
    digest_file(source_file, contents->digest);
    int byte;
    while ((byte = fgetc(in)) != EOF) if (fputc(byte, out) == EOF) { copy_errors++; break; }
    if (fclose(in) || fclose(out)) copy_errors++;
    if (!strcmp(fault, "cut")) _exit(86);
    if (!strcmp(fault, "full")) copy_errors++;
    if (!strcmp(fault, "corrupt")) { out = fopen(file, "r+b"); fputc('*', out); fclose(out); }
    if (!strcmp(fault, "changed-native")) { out = fopen(source_file, "r+b"); fputc('!', out); fclose(out); }
}
static void save_contents_finish(SaveContents *contents, unsigned char digest[32]) {
    memcpy(digest, contents->digest, 32);
}
static int copy_verified_save(FsFileSystem *fs, const char *path, const unsigned char expected[32]) {
    (void)fs;
    char file[512]; unsigned char actual[32];
    snprintf(file, sizeof file, "%s/progress.dat", path);
    digest_file(file, actual);
    return memcmp(actual, expected, 32) != 0;
}
static int native_save_tree_digest(FsFileSystem *fs, unsigned char digest[32]) {
    (void)fs; digest_file(source_file, digest); return 0;
}
static int fsdevCommitDevice(const char *name) {
    if (strcmp(name, "sdmc")) return -1;
    ++commits;
    return (!strcmp(fault, "pre-commit") && commits == 1) ||
           (!strcmp(fault, "post-commit") && commits == 2) ? -1 : 0;
}
static FsFileSystem *fsdevGetDeviceFileSystem(const char *name) {
    return strcmp(name, "sdmc") ? NULL : &sd;
}
static int fsFsRenameDirectory(FsFileSystem *fs, const char *from, const char *to) {
    (void)fs;
    char old[512], new[512];
    snprintf(old, sizeof old, "sdmc:%s", from);
    snprintf(new, sizeof new, "sdmc:%s", to);
    if (!strcmp(fault, "race")) { if (mkdir(new, 0700)) abort(); }
    if (!access(new, F_OK)) { errno = EEXIST; return -1; }
    return rename(old, new);
}
static bool lfs_in_place(void) { return false; }
static u64 folder_of(u64 id) { return id & ~UINT64_C(0xfff); }
static int donor_saves(u64 donor, FsSaveDataInfo *users, int maximum) {
    (void)donor;
    if (maximum < 1) abort();
    users[0] = (FsSaveDataInfo){.uid = {{1, 2}}, .save_data_id = 7};
    return 1;
}
static Result fsReadSaveDataFileSystemExtraDataBySaveDataSpaceId(
    FsSaveDataExtraData *out, size_t size, int space, u64 id) {
    if (size != sizeof *out || space != FsSaveDataSpaceId_User || id != 7) abort();
    *out = native_size;
    return 0;
}
static Result fsExtendSaveDataFileSystem(int space, u64 id, int64_t data, int64_t journal) {
    if (space != FsSaveDataSpaceId_User || id != 7) abort();
    ++extensions;
    native_size.data_size = data;
    native_size.journal_size = journal;
    return 0;
}
static void appletBeginBlockingHomeButton(int x) { (void)x; }
static void appletEndBlockingHomeButton(void) {}
static void fits_forget(void) {}
''' + helpers + r'''
int main(int argc, char **argv) {
    if (argc != 3 || chdir(argv[2])) return 2;
    fault = argv[1];
    LfsPreview preview = {.small = true, .donor = UINT64_C(0x0100000000010000),
                          .need = 0x10000, .need_journal = 0x4000};
    char msg[512];
    const int result = lfs_enlarge(&preview, "sdmc:/data", msg, sizeof msg);
    printf("%s %d %d\n", result ? "error" : "ready", commits, extensions);
}
'''


def files(path):
    return {p.relative_to(path).as_posix(): p.read_bytes() for p in path.rglob("*") if p.is_file()}


with tempfile.TemporaryDirectory(prefix="brerun-enlarge-gate-") as temp:
    work = Path(temp)
    program = work / "gate.c"
    program.write_text(runner)
    exe = work / "gate"
    subprocess.run(["cc", "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror", str(program), "-o", str(exe)], check=True)
    uid = "00000000000000020000000000000001"
    for fault in ("normal", "open", "corrupt", "changed-native", "full", "pre-commit",
                  "post-commit", "race", "cut"):
        card = work / fault
        top = card / "sdmc:/nx2/.donor-saves/0100000000010000/before-enlarge"
        old = top / uid
        old.mkdir(parents=True)
        (old / "old.sav").write_bytes(b"old original backup")
        source_dir = card / "source"
        source_dir.mkdir()
        (card / "sdmc:/data").mkdir()
        (source_dir / "progress.dat").write_bytes(b"current donor progress" * 1024)
        before = files(old)
        source_before = files(source_dir)
        result = subprocess.run([str(exe), fault, str(card)], capture_output=True, text=True, timeout=5)
        if fault == "cut":
            assert result.returncode == 86, result
            assert any(p.name.startswith(".pending-") for p in top.iterdir())
            result = subprocess.run([str(exe), "normal", str(card)], capture_output=True, text=True, timeout=5)
            assert result.returncode == 0 and result.stdout.startswith("ready 2 1"), result
        else:
            assert result.returncode == 0, result
            assert result.stdout.startswith(("ready 2 1" if fault == "normal" else "error ")), result
            if fault == "pre-commit": assert result.stdout.startswith("error 1 0")
            if fault == "post-commit": assert result.stdout.startswith("error 2 0")
            if fault not in ("normal", "pre-commit", "post-commit"):
                assert result.stdout.startswith("error ") and result.stdout.strip().endswith(" 0"), result
        assert files(old) == before
        if fault != "changed-native": assert files(source_dir) == source_before
        published = [p for p in top.iterdir() if p.name.startswith(uid + "-")]
        if fault in ("normal", "cut", "post-commit"):
            assert len(published) == 1 and files(published[0]) == source_before
        elif fault == "race":
            assert len(published) == 1 and files(published[0]) == {}
        else:
            assert published == []

print("Donor enlarge caller: fsExtend ran only after verified publication and both SD commits.")
print("Old backup preserved across copy corruption, changed source, full card, collisions, process cut and retry.")
