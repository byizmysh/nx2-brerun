#include "save_history.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define ACCOUNT "0123456789abcdef0123456789abcdef"
#define HIDDEN_ACCOUNT "fedcba9876543210fedcba9876543210"
static const char *fault_name;
static bool omit_silently;
static const char *add_during_copy;
static unsigned slot_opens;
static int report_fd = -1;
static bool corrupt_report;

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

int __real_fsync(int);
int __wrap_fsync(int fd) {
    if (corrupt_report && fd == report_fd) {
        assert(pwrite(fd, "?", 1, 0) == 1);
        report_fd = -1;
        corrupt_report = false;
    }
    return __real_fsync(fd);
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

int main(void) {
    const uint64_t game = UINT64_C(0x0100000000001000);
    char out[512];
    assert(!mkdir("sdmc:", 0700) && !mkdir("slot", 0700));
    assert(!mkdir("slot/" ACCOUNT, 0700) && !mkdir("slot/" HIDDEN_ACCOUNT, 0700));
    assert(!mkdir("slot/" ACCOUNT "/глава", 0700));
    write_data("slot/" ACCOUNT "/.hidden", "one");
    write_data("slot/" ACCOUNT "/глава/進行 100%.bin", "two");
    write_data("slot/" HIDDEN_ACCOUNT "/other", "three");
    write_data("slot/debug.txt", "skip");

    fault_name = "進行 100%.bin";
    omit_silently = true;
    assert(!iz_save_history_export("slot", game, 1, out) && !out[0]);
    fault_name = HIDDEN_ACCOUNT;
    assert(!iz_save_history_export("slot", game, 1, out) && !out[0]);
    fault_name = "進行 100%.bin";
    omit_silently = false;
    assert(!iz_save_history_export("slot", game, 1, out) && !out[0]);
    fault_name = NULL;
    add_during_copy = "slot/" ACCOUNT "/added";
    assert(!iz_save_history_export("slot", game, 1, out) && !out[0] && !add_during_copy);
    assert(!unlink("slot/" ACCOUNT "/added"));
    corrupt_report = true;
    assert(!iz_save_history_export("slot", game, 1, out) && !out[0] && !corrupt_report);
    DIR *exports = opendir("sdmc:/BreRun/exports/0100000000001000");
    assert(exports);
    struct dirent *entry;
    while ((entry = readdir(exports)))
        assert(entry->d_name[0] == '.');
    assert(!closedir(exports));
    assert(iz_save_history_export("slot", game, 1, out));
    check_data(out, ACCOUNT "/.hidden", "one");
    check_data(out, ACCOUNT "/глава/進行 100%.bin", "two");
    check_data(out, HIDDEN_ACCOUNT "/other", "three");
    check_data(out, "BreRun-files.tsv",
        "type\tbytes\tpath\n"
        "dir\t0\t" ACCOUNT "\n"
        "file\t3\t" ACCOUNT "/.hidden\n"
        "dir\t0\t" ACCOUNT "/глава\n"
        "file\t3\t" ACCOUNT "/глава/進行 100%25.bin\n"
        "dir\t0\t" HIDDEN_ACCOUNT "\n"
        "file\t5\t" HIDDEN_ACCOUNT "/other\n");
    puts("Save export: named readback, two profiles, hidden/Unicode paths, skipped entries, I/O errors, changed inventory and corrupt report passed.");
}
