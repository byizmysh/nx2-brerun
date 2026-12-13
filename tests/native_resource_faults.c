// SPDX-License-Identifier: GPL-2.0-or-later
// Production staging/recovery against a temporary directory, with syscall faults.
#include "layered/native_resources.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { NORMAL, SHORT_WRITE, NO_SPACE, ZERO_WRITE, INTERRUPT, SYNC, RENAME_FIRST, RENAME_SECOND };
static int fault, writes, renames;
ssize_t __real_write(int fd, const void *buf, size_t count);
int __real_fsync(int fd);
int __real_rename(const char *old, const char *next);
ssize_t __wrap_write(int fd, const void *buf, size_t count) {
    ++writes;
    if (fault == ZERO_WRITE) return 0;
    if (fault == INTERRUPT) { errno = EINTR; return -1; }
    if (fault == NO_SPACE && writes > 1) { errno = ENOSPC; return -1; }
    if ((fault == SHORT_WRITE || fault == NO_SPACE) && count > 7) count = 7;
    return __real_write(fd, buf, count);
}
int __wrap_fsync(int fd) {
    if (fault == SYNC) { errno = EIO; return -1; }
    return __real_fsync(fd);
}
int __wrap_rename(const char *old, const char *next) {
    ++renames;
    if ((fault == RENAME_FIRST && renames == 1) || (fault == RENAME_SECOND && renames == 2)) {
        errno = EIO; return -1;
    }
    return __real_rename(old, next);
}
static void file(const char *path, const void *bytes, size_t size) {
    FILE *f = fopen(path, "wb");
    assert(f && fwrite(bytes, 1, size, f) == size && !fclose(f));
}
static void equals(const char *path, const void *bytes, size_t size) {
    unsigned char data[1024];
    FILE *f = fopen(path, "rb");
    assert(f && fread(data, 1, sizeof data, f) == size && !ferror(f));
    assert(!memcmp(data, bytes, size) && !fclose(f));
}
int main(void) {
    assert(!mkdir("exefs", 0700));
    const char original[] = "original descriptor", foreign[] = "user's different file";
    unsigned char replacement[500];
    memset(replacement, 0x37, sizeof replacement);
    const char *active = "exefs/main.npdm", *backup = ".brerun-memory.original";
    IzNativeResourceEdit edit;
    for (int present = 0; present < 2; ++present) {
        for (int scenario = NORMAL; scenario <= RENAME_SECOND; ++scenario) {
            if (present) file(active, original, sizeof original);
            assert(iz_native_resource_plan(".", replacement, sizeof replacement, &edit));
            assert(edit.mode == (present ? 1 : 2));
            fault = scenario; writes = renames = 0;
            bool applied = iz_native_resource_apply(".", replacement, sizeof replacement, &edit);
            bool success = scenario == NORMAL || scenario == SHORT_WRITE || (!present && scenario == RENAME_SECOND);
            assert(applied == success);
            fault = NORMAL;
            if (applied) equals(active, replacement, sizeof replacement);
            assert(iz_native_resource_restore(".", &edit));
            assert(iz_native_resource_restore(".", &edit));
            assert(access(backup, F_OK) && access(".brerun-memory.new", F_OK));
            if (present) { equals(active, original, sizeof original); assert(!unlink(active)); }
            else assert(access(active, F_OK));
        }
    }
    file(active, original, sizeof original);
    assert(iz_native_resource_plan(".", NULL, 0, &edit));
    fault = RENAME_FIRST; renames = 0;
    assert(!iz_native_resource_apply(".", NULL, 0, &edit));
    assert(iz_native_resource_restore(".", &edit));
    equals(active, original, sizeof original);
    fault = RENAME_SECOND; renames = 0;
    assert(iz_native_resource_apply(".", NULL, 0, &edit));
    assert(!iz_native_resource_restore(".", &edit));
    equals(backup, original, sizeof original);
    fault = NORMAL;
    assert(iz_native_resource_restore(".", &edit));
    equals(active, original, sizeof original);
    assert(iz_native_resource_plan(".", replacement, sizeof replacement, &edit));
    assert(iz_native_resource_apply(".", replacement, sizeof replacement, &edit));
    // Failed rename during restoration remains retryable, with the original intact.
    fault = RENAME_FIRST; renames = 0;
    assert(!iz_native_resource_restore(".", &edit));
    equals(backup, original, sizeof original);
    fault = NORMAL;
    assert(iz_native_resource_restore(".", &edit));
    equals(active, original, sizeof original);
    assert(iz_native_resource_plan(".", replacement, sizeof replacement, &edit));
    assert(iz_native_resource_apply(".", replacement, sizeof replacement, &edit));
    file(backup, foreign, sizeof foreign);
    assert(!iz_native_resource_restore(".", &edit));
    equals(backup, foreign, sizeof foreign);
    equals(active, replacement, sizeof replacement);
    file(backup, original, sizeof original);
    assert(!unlink(active) && !symlink("../.brerun-memory.original", active));
    assert(!iz_native_resource_restore(".", &edit));
    equals(backup, original, sizeof original);
    assert(!unlink(active));
    assert(iz_native_resource_restore(".", &edit));
    equals(active, original, sizeof original);
    puts("Native resources: short/zero/interrupted/full-disk writes, sync/rename failures, repeated recovery and foreign files passed.");
}
