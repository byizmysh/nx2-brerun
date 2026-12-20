#include "save_history.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define ACCOUNT "0123456789abcdef0123456789abcdef"
#define HIDDEN_ACCOUNT "fedcba9876543210fedcba9876543210"
#define EXPORT_ROOT "sdmc:/BreRun/exports/0100000000001000"
#define TEST_LEAF "slot-2-20000101-000000Z-000"
#define TEST_STAGE EXPORT_ROOT "/.pending-" TEST_LEAF
#define TEST_TARGET EXPORT_ROOT "/" TEST_LEAF
#define CUT_BEFORE_LEAF "slot-2-20000101-000000Z-001"
#define CUT_AFTER_LEAF "slot-2-20000101-000000Z-002"
static const char *fault_name;
static bool omit_silently;
static const char *add_during_copy;
static unsigned slot_opens;
static int report_fd = -1;
static bool corrupt_report;
static const char *sync_fault_path;
static bool sync_fault_after_rename;
static enum { RENAME_NORMAL, RENAME_OCCUPIED, RENAME_CUT_BEFORE, RENAME_CUT_AFTER } rename_fault;
static char published[IZ_HISTORY_PATH];

static void write_data(const char *path, const char *value);

DIR *__real_opendir(const char *);
DIR *__wrap_opendir(const char *path) {
    if (add_during_copy && !strcmp(path, "slot") && ++slot_opens == 2) {
        FILE *f = fopen(add_during_copy, "wb");
        assert(f && fputs("new", f) >= 0 && !fclose(f));
        add_during_copy = NULL;
    }
    return __real_opendir(path);
}

int __real_open(const char *, int, ...);
int __wrap_open(const char *path, int flags, ...) {
    if (!(flags & O_CREAT)) return __real_open(path, flags);
    va_list args;
    va_start(args, flags);
    int mode = va_arg(args, int);
    va_end(args);
    int fd = __real_open(path, flags, mode);
    if (corrupt_report && strstr(path, "/BreRun-files.tsv")) report_fd = fd;
    return fd;
}

static bool fd_names_path(int fd, const char *path) {
    char fd_name[64], actual[PATH_MAX], cwd[PATH_MAX], expected[PATH_MAX];
    snprintf(fd_name, sizeof fd_name, "/proc/self/fd/%d", fd);
    const ssize_t size = readlink(fd_name, actual, sizeof actual - 1);
    assert(size >= 0);
    actual[size] = 0;
    assert(getcwd(cwd, sizeof cwd));
    const int length = snprintf(expected, sizeof expected, "%s/%s", cwd, path);
    assert(length > 0 && (size_t)length < sizeof expected);
    return !strcmp(expected, actual);
}

int __real_fsync(int);
int __wrap_fsync(int fd) {
    if (corrupt_report && fd == report_fd) {
        assert(pwrite(fd, "?", 1, 0) == 1);
        report_fd = -1;
        corrupt_report = false;
    }
    if (sync_fault_path && (published[0] != 0) == sync_fault_after_rename &&
        fd_names_path(fd, sync_fault_path)) {
        sync_fault_path = NULL;
        errno = EIO;
        return -1;
    }
    return __real_fsync(fd);
}

int __real_renameat2(int from, const char *old_path, int to, const char *new_path, unsigned flags);
int __wrap_renameat2(int from, const char *old_path, int to, const char *new_path, unsigned flags) {
    const bool exporting = !strncmp(old_path, EXPORT_ROOT "/.pending-", sizeof(EXPORT_ROOT "/.pending-") - 1) &&
                           !strncmp(new_path, EXPORT_ROOT "/slot-", sizeof(EXPORT_ROOT "/slot-") - 1);
    if (exporting && rename_fault == RENAME_CUT_BEFORE) _exit(86);
    if (exporting && rename_fault == RENAME_OCCUPIED) {
        assert(!strcmp(new_path, TEST_TARGET) && !mkdir(new_path, 0700));
        write_data(TEST_TARGET "/keep", "foreign export");
        rename_fault = RENAME_NORMAL;
    }
    const int rc = __real_renameat2(from, old_path, to, new_path, flags);
    if (!rc && exporting) {
        assert(strlen(new_path) < sizeof published);
        strcpy(published, new_path);
        if (rename_fault == RENAME_CUT_AFTER) _exit(86);
    }
    return rc;
}

struct dirent *__real_readdir(DIR *);
struct dirent *__wrap_readdir(DIR *dir) {
    struct dirent *entry;
    do {
        entry = __real_readdir(dir);
        if (!entry || !fault_name || strcmp(entry->d_name, fault_name)) return entry;
        if (!omit_silently) {
            errno = EIO;
            return NULL;
        }
    } while (true);
}

static void write_data(const char *path, const char *value) {
    FILE *f = fopen(path, "wb");
    assert(f && fputs(value, f) >= 0 && !fclose(f));
}

static void check_data(const char *root, const char *relative, const char *value) {
    char path[704], data[2048];
    assert(snprintf(path, sizeof path, "%s/%s", root, relative) < (int)sizeof path);
    FILE *f = fopen(path, "rb");
    assert(f);
    size_t n = fread(data, 1, sizeof data, f);
    assert(!ferror(f) && !fclose(f) && strlen(value) == n && !memcmp(data, value, n));
}

static void check_export(const char *path) {
    check_data(path, ACCOUNT "/.hidden", "one");
    check_data(path, ACCOUNT "/Chapter-Ω/進行 100%.bin", "two");
    check_data(path, HIDDEN_ACCOUNT "/other", "three");
    check_data(path, "BreRun-files.tsv",
        "type\tbytes\tpath\n"
        "dir\t0\t" ACCOUNT "\n"
        "file\t3\t" ACCOUNT "/.hidden\n"
        "dir\t0\t" ACCOUNT "/Chapter-Ω\n"
        "file\t3\t" ACCOUNT "/Chapter-Ω/進行 100%25.bin\n"
        "dir\t0\t" HIDDEN_ACCOUNT "\n"
        "file\t5\t" HIDDEN_ACCOUNT "/other\n");
}

static void missing(const char *path) {
    struct stat status;
    assert(lstat(path, &status) && errno == ENOENT);
}

static void run_cut(const char *leaf, bool after_rename) {
    const pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        rename_fault = after_rename ? RENAME_CUT_AFTER : RENAME_CUT_BEFORE;
        iz_export_save_accounts_new("slot", EXPORT_ROOT, leaf);
        _exit(87);
    }
    int status;
    assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 86);
}

int main(void) {
    const uint64_t game = UINT64_C(0x0100000000001000);
    char out[512];
    assert(!mkdir("sdmc:", 0700) && !mkdir("slot", 0700));
    assert(!mkdir("slot/" ACCOUNT, 0700) && !mkdir("slot/" HIDDEN_ACCOUNT, 0700));
    assert(!mkdir("slot/" ACCOUNT "/Chapter-Ω", 0700));
    write_data("slot/" ACCOUNT "/.hidden", "one");
    write_data("slot/" ACCOUNT "/Chapter-Ω/進行 100%.bin", "two");
    write_data("slot/" HIDDEN_ACCOUNT "/other", "three");
    write_data("slot/debug.txt", "skip");

    fault_name = "進行 100%.bin";
    omit_silently = true;
    assert(iz_save_history_export("slot", game, 1, out) == IZ_SAVE_BACKUP_ERROR && !out[0]);
    fault_name = HIDDEN_ACCOUNT;
    assert(iz_save_history_export("slot", game, 1, out) == IZ_SAVE_BACKUP_ERROR && !out[0]);
    fault_name = "進行 100%.bin";
    omit_silently = false;
    assert(iz_save_history_export("slot", game, 1, out) == IZ_SAVE_BACKUP_ERROR && !out[0]);
    fault_name = NULL;
    add_during_copy = "slot/" ACCOUNT "/added";
    assert(iz_save_history_export("slot", game, 1, out) == IZ_SAVE_BACKUP_ERROR && !out[0] && !add_during_copy);
    assert(!unlink("slot/" ACCOUNT "/added"));
    corrupt_report = true;
    assert(iz_save_history_export("slot", game, 1, out) == IZ_SAVE_BACKUP_ERROR && !out[0] && !corrupt_report);
    DIR *exports = opendir(EXPORT_ROOT);
    assert(exports);
    struct dirent *entry;
    while ((entry = readdir(exports)))
        assert(entry->d_name[0] == '.');
    assert(!closedir(exports));
    assert(iz_save_history_export("slot", game, 1, out) == IZ_SAVE_BACKUP_DONE);
    assert(!strcmp(out, published));
    check_export(out);
    char first[IZ_HISTORY_PATH];
    strcpy(first, out);

    static const char *const before_rename_faults[] = {
        TEST_STAGE "/" ACCOUNT "/.hidden", TEST_STAGE "/BreRun-files.tsv",
        TEST_STAGE "/" ACCOUNT "/Chapter-Ω", TEST_STAGE, EXPORT_ROOT
    };
    for (size_t i = 0; i < sizeof before_rename_faults / sizeof *before_rename_faults; ++i) {
        published[0] = 0;
        sync_fault_path = before_rename_faults[i];
        sync_fault_after_rename = false;
        assert(iz_export_save_accounts_new("slot", EXPORT_ROOT, TEST_LEAF) == IZ_SAVE_BACKUP_ERROR);
        assert(!sync_fault_path && !published[0]);
        missing(TEST_STAGE);
        missing(TEST_TARGET);
    }
    static const char *const created_ancestors[] = {"sdmc:/BreRun/exports", "sdmc:/BreRun", "sdmc:"};
    for (size_t i = 0; i < sizeof created_ancestors / sizeof *created_ancestors; ++i) {
        sync_fault_path = created_ancestors[i];
        strcpy(out, first);
        assert(iz_save_history_export("slot", game, 1, out) == IZ_SAVE_BACKUP_ERROR && !out[0]);
        assert(!sync_fault_path && !published[0]);
    }

    published[0] = 0;
    sync_fault_path = EXPORT_ROOT;
    sync_fault_after_rename = true;
    assert(iz_save_history_export("slot", game, 1, out) == IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED);
    assert(!sync_fault_path && out[0] && !strcmp(out, published) && strcmp(out, first));
    check_export(out);
    check_export(first);

    published[0] = 0;
    rename_fault = RENAME_OCCUPIED;
    assert(iz_export_save_accounts_new("slot", EXPORT_ROOT, TEST_LEAF) == IZ_SAVE_BACKUP_ERROR);
    assert(rename_fault == RENAME_NORMAL && !published[0]);
    check_data(TEST_TARGET, "keep", "foreign export");
    missing(TEST_TARGET "/" ACCOUNT);
    missing(TEST_STAGE);

    run_cut(CUT_BEFORE_LEAF, false);
    missing(EXPORT_ROOT "/" CUT_BEFORE_LEAF);
    check_export(EXPORT_ROOT "/.pending-" CUT_BEFORE_LEAF);
    run_cut(CUT_AFTER_LEAF, true);
    missing(EXPORT_ROOT "/.pending-" CUT_AFTER_LEAF);
    check_export(EXPORT_ROOT "/" CUT_AFTER_LEAF);

    assert(!mkdir("empty", 0700));
    assert(iz_save_history_export("empty", game, 1, out) == IZ_SAVE_BACKUP_EMPTY && !out[0]);
    strcpy(out, first);
    assert(iz_save_history_export("slot", game, 0, out) == IZ_SAVE_BACKUP_ERROR && !out[0]);
    check_export(first);
    check_data("slot", "debug.txt", "skip");
    check_data("slot", ACCOUNT "/.hidden", "one");
    check_data("slot", ACCOUNT "/Chapter-Ω/進行 100%.bin", "two");
    check_data("slot", HIDDEN_ACCOUNT "/other", "three");
    missing("slot/BreRun-files.tsv");
    puts("Save export: named readback, two profiles, hidden/Unicode paths, skipped entries, I/O errors, changed inventory and corrupt report passed.");
    puts("Save export: exact file and directory flush faults, parent commit, no-replace race and process cuts passed.");
}
