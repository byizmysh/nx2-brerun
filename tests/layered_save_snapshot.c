#define _POSIX_C_SOURCE 200809L
#include "save_backup.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char uid[] = "0123456789abcdef0123456789abcdef";
static int fail_flush, corrupt_flush;
int __real_fsync(int fd);
int __wrap_fsync(int fd) {
    if (fail_flush) { fail_flush = 0; errno = ENOSPC; return -1; }
    const int rc = __real_fsync(fd);
    if (!rc && corrupt_flush) {
        corrupt_flush = 0;
        assert(pwrite(fd, "!", 1, 0) == 1);
    }
    return rc;
}
static void path(char out[512], const char *root, const char *leaf) {
    const int n = snprintf(out, 512, "%s/%s", root, leaf);
    assert(n > 0 && n < 512);
}
static void folder(const char *p) { assert(!mkdir(p, 0777)); }
static void write_file(const char *p, const void *bytes, size_t count) {
    FILE *f = fopen(p, "wb"); assert(f);
    assert(fwrite(bytes, 1, count, f) == count); assert(!fclose(f));
}
static void expect_file(const char *p, const void *bytes, size_t count) {
    unsigned char *data = malloc(count + 1); assert(data);
    FILE *f = fopen(p, "rb"); assert(f);
    assert(fread(data, 1, count + 1, f) == count);
    assert(!ferror(f)); assert(!memcmp(data, bytes, count));
    assert(!fclose(f)); free(data);
}
static int exists(const char *p) { struct stat st; return !lstat(p, &st); }
static void slot_file(const char *root, const char *name, char slot[512], char user[512], char file[512]) {
    path(slot, root, name); folder(slot);
    path(user, slot, uid); folder(user);
    path(file, user, "save.bin");
    write_file(file, "confirmed-save", 14);
}
int main(int argc, char **argv) {
    assert(argc == 2); folder(argv[1]);
    char slot[512], user[512], file[512], output[512], backup[512], other[512];
    path(slot, argv[1], "missing");
    assert(iz_snapshot_layered_saves(slot, "attempt", output, sizeof output) == IZ_SAVE_BACKUP_EMPTY);
    assert(!*output);
    folder(slot); path(user, slot, uid); folder(user);
    assert(iz_snapshot_layered_saves(slot, "attempt", output, sizeof output) == IZ_SAVE_BACKUP_EMPTY);
    assert(!*output);

    slot_file(argv[1], "fidelity", slot, user, file);
    unsigned char *bytes = malloc(150001); assert(bytes);
    for (size_t i = 0; i < 150001; ++i) bytes[i] = (unsigned char)(i * 13 + 19);
    write_file(file, bytes, 150001);
    path(other, user, "empty"); folder(other);
    path(other, user, "nested"); folder(other);
    char nested[512]; path(nested, other, "zero"); write_file(nested, "", 0);
    path(other, slot, ".brerun-runtime.txt"); write_file(other, "diagnostic", 10);
    assert(iz_snapshot_layered_saves(slot, "001122", output, sizeof output) == IZ_SAVE_BACKUP_DONE);
    strcpy(backup, output);
    path(other, backup, uid); path(nested, other, "save.bin"); expect_file(nested, bytes, 150001);
    expect_file(file, bytes, 150001);
    path(other, backup, ".brerun-runtime.txt"); assert(!exists(other));
    path(other, backup, uid); path(nested, other, "empty"); assert(exists(nested));
    assert(iz_snapshot_layered_saves(slot, "001122", output, sizeof output) == IZ_SAVE_BACKUP_DONE);
    assert(strcmp(backup, output));
    path(other, backup, uid); path(nested, other, "save.bin"); expect_file(nested, bytes, 150001);
    free(bytes);

    slot_file(argv[1], "collision", slot, user, file);
    const int length = snprintf(backup, sizeof backup, "%s.backups", slot); assert(length > 0 && length < 512);
    folder(backup);
    path(other, backup, "attempt-000"); folder(other); path(nested, other, "old"); write_file(nested, "old", 3);
    path(other, backup, ".pending-attempt-001"); folder(other);
    assert(iz_snapshot_layered_saves(slot, "attempt", output, sizeof output) == IZ_SAVE_BACKUP_DONE);
    assert(strstr(output, "/attempt-002")); expect_file(nested, "old", 3); assert(exists(other));

    slot_file(argv[1], "failure", slot, user, file);
    assert(iz_snapshot_layered_saves(slot, "first", backup, sizeof backup) == IZ_SAVE_BACKUP_DONE);
    fail_flush = 1;
    assert(iz_snapshot_layered_saves(slot, "full-card", output, sizeof output) == IZ_SAVE_BACKUP_ERROR);
    assert(!*output); expect_file(file, "confirmed-save", 14);
    path(other, backup, uid); path(nested, other, "save.bin"); expect_file(nested, "confirmed-save", 14);
    corrupt_flush = 1;
    assert(iz_snapshot_layered_saves(slot, "corrupt-readback", output, sizeof output) == IZ_SAVE_BACKUP_ERROR);
    assert(!*output); expect_file(file, "confirmed-save", 14); expect_file(nested, "confirmed-save", 14);

    slot_file(argv[1], "symlink", slot, user, file);
    path(other, user, "unsafe-link"); assert(!symlink(file, other));
    assert(iz_snapshot_layered_saves(slot, "links", output, sizeof output) == IZ_SAVE_BACKUP_ERROR);
    expect_file(file, "confirmed-save", 14);
    path(other, argv[1], "symlink-root"); assert(!symlink(slot, other));
    assert(iz_snapshot_layered_saves(other, "links", output, sizeof output) == IZ_SAVE_BACKUP_ERROR);
    assert(iz_snapshot_layered_saves(slot, "../escape", output, sizeof output) == IZ_SAVE_BACKUP_ERROR);
    assert(iz_snapshot_layered_saves(slot, "tiny", output, 1) == IZ_SAVE_BACKUP_ERROR);
    puts("Layered save snapshots: full-tree readback, empty/missing slots, collisions, symlinks, full-card and corruption failures passed");
    return 0;
}
