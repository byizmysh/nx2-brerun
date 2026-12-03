#define _POSIX_C_SOURCE 200809L
#include "save_backup.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static const char uid[] = "0123456789abcdef0123456789abcdef";
static int fail_flush, corrupt_flush;
static const char *sync_fault_path, *required_sidecar, *watched_target;
static bool sync_fault_after_rename, target_renamed;
static enum { RENAME_NORMAL, RENAME_OCCUPIED, RENAME_CUT_BEFORE, RENAME_CUT_AFTER } rename_fault;
#define PENDING_MARK ".brerun-snapshot-pending"

static bool fd_names_path(int fd, const char *path) {
    char fd_name[64], actual[PATH_MAX], cwd[PATH_MAX], absolute[PATH_MAX];
    snprintf(fd_name, sizeof fd_name, "/proc/self/fd/%d", fd);
    const ssize_t size = readlink(fd_name, actual, sizeof actual - 1);
    assert(size >= 0);
    actual[size] = 0;
    if (*path == '/') return !strcmp(path, actual);
    assert(getcwd(cwd, sizeof cwd));
    const int length = snprintf(absolute, sizeof absolute, "%s/%s", cwd, path);
    assert(length > 0 && (size_t)length < sizeof absolute);
    return !strcmp(absolute, actual);
}

int __real_fsync(int fd);
int __wrap_fsync(int fd) {
    if (fail_flush) { fail_flush = 0; errno = ENOSPC; return -1; }
    if (sync_fault_path && target_renamed == sync_fault_after_rename &&
        (!required_sidecar || !access(required_sidecar, F_OK)) && fd_names_path(fd, sync_fault_path)) {
        sync_fault_path = NULL;
        errno = EIO;
        return -1;
    }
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
static void side_path(char out[512], const char *path, const char *suffix) {
    const int n = snprintf(out, 512, "%s%s", path, suffix);
    assert(n > 0 && n < 512);
}
static void folder(const char *p) { assert(!mkdir(p, 0777)); }
static void write_file(const char *p, const void *bytes, size_t count) {
    FILE *f = fopen(p, "wb"); assert(f);
    assert(fwrite(bytes, 1, count, f) == count); assert(!fclose(f));
}
int __real_renameat2(int from, const char *old_path, int to, const char *new_path, unsigned flags);
int __wrap_renameat2(int from, const char *old_path, int to, const char *new_path, unsigned flags) {
    const bool publishing = watched_target && !strcmp(new_path, watched_target);
    if (publishing && rename_fault == RENAME_CUT_BEFORE) _exit(86);
    if (publishing && rename_fault == RENAME_OCCUPIED) {
        assert(!mkdir(new_path, 0700));
        char foreign[512];
        path(foreign, new_path, "original");
        write_file(foreign, "foreign snapshot", 16);
        rename_fault = RENAME_NORMAL;
    }
    const int rc = __real_renameat2(from, old_path, to, new_path, flags);
    if (!rc && publishing) {
        target_renamed = true;
        if (rename_fault == RENAME_CUT_AFTER) _exit(86);
    }
    return rc;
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

static void check_payload(const char *snapshot) {
    char profile[512], file[512];
    path(profile, snapshot, uid);
    path(file, profile, "save.bin");
    expect_file(file, "confirmed-save", 14);
}

static void cut_snapshot(const char *slot, const char *attempt, bool after_rename) {
    const pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        char output[512];
        rename_fault = after_rename ? RENAME_CUT_AFTER : RENAME_CUT_BEFORE;
        iz_snapshot_layered_saves(slot, attempt, output, sizeof output);
        _exit(87);
    }
    int status;
    assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 86);
}

static void test_durability(const char *root) {
    char slot[512], user[512], file[512], folder_path[512], target[512], stage[512], mark[512], output[512];
    slot_file(root, "durable", slot, user, file);
    side_path(folder_path, slot, ".backups");
    char prior[6][512];
    for (unsigned i = 0; i < sizeof prior / sizeof *prior; ++i) {
        char attempt[24];
        snprintf(attempt, sizeof attempt, "%016x", 100 + i);
        assert(iz_snapshot_layered_saves(slot, attempt, prior[i], sizeof prior[i]) == IZ_SAVE_BACKUP_DONE);
    }
    char preference[512];
    side_path(preference, slot, ".retention");
    const char keep[] = "BreRun duplicates v1 keep=5\n";
    write_file(preference, keep, sizeof keep - 1);
    assert(iz_save_retention(slot) == 5);

    path(target, folder_path, "prepublish-000");
    path(stage, folder_path, ".pending-prepublish-000");
    char staged_user[512], staged_mark[512];
    path(staged_user, stage, uid);
    path(staged_mark, stage, PENDING_MARK);
    const char *const before_rename_faults[] = {staged_user, staged_mark, stage, folder_path, root};
    watched_target = target;
    for (size_t i = 0; i < sizeof before_rename_faults / sizeof *before_rename_faults; ++i) {
        target_renamed = false;
        sync_fault_after_rename = false;
        sync_fault_path = before_rename_faults[i];
        assert(iz_snapshot_layered_saves(slot, "prepublish", output, sizeof output) == IZ_SAVE_BACKUP_ERROR);
        assert(!sync_fault_path && !target_renamed && !output[0]);
        assert(!exists(stage) && !exists(target));
    }

    const struct {
        const char *attempt, *suffix;
        bool sidecar_file, after_sidecar;
    } late_faults[] = {
        {"0000000000000a01", ".managed", false, false},
        {"0000000000000a02", ".managed", true, false},
        {"0000000000000a03", ".managed", false, true},
        {"manual-proof-fault", ".verified", true, false},
    };
    for (size_t i = 0; i < sizeof late_faults / sizeof *late_faults; ++i) {
        char name[64], sidecar[512];
        snprintf(name, sizeof name, "%s-000", late_faults[i].attempt);
        path(target, folder_path, name);
        side_path(sidecar, target, late_faults[i].suffix);
        target_renamed = false;
        sync_fault_after_rename = true;
        sync_fault_path = late_faults[i].sidecar_file ? sidecar : folder_path;
        required_sidecar = late_faults[i].after_sidecar ? sidecar : NULL;
        assert(iz_snapshot_layered_saves(slot, late_faults[i].attempt, output, sizeof output) ==
               IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED);
        assert(!sync_fault_path && target_renamed && !strcmp(output, target));
        required_sidecar = NULL;
        check_payload(target);
        path(mark, target, PENDING_MARK);
        assert(exists(mark));
        const bool has_proof = exists(sidecar);
        assert(has_proof == late_faults[i].after_sidecar);
        assert(iz_save_snapshot_unconfirmed(target) == !has_proof);
        time_t when = 0;
        assert(iz_save_snapshot_publication(target, name, &when) && (when > 0) == has_proof);
        for (size_t j = 0; j < sizeof prior / sizeof *prior; ++j) check_payload(prior[j]);
        expect_file(preference, keep, sizeof keep - 1);
    }

    path(target, folder_path, "occupied-000");
    path(stage, folder_path, ".pending-occupied-000");
    rename_fault = RENAME_OCCUPIED;
    assert(iz_snapshot_layered_saves(slot, "occupied", output, sizeof output) == IZ_SAVE_BACKUP_ERROR);
    assert(!output[0] && rename_fault == RENAME_NORMAL && !exists(stage));
    path(mark, target, "original");
    expect_file(mark, "foreign snapshot", 16);
    assert(!iz_save_snapshot_unconfirmed(target)); // An earlier snapshot without either mark remains readable.

    path(target, folder_path, "cut-before-000");
    path(stage, folder_path, ".pending-cut-before-000");
    cut_snapshot(slot, "cut-before", false);
    assert(!exists(target));
    check_payload(stage);
    path(mark, stage, PENDING_MARK);
    assert(exists(mark));

    path(target, folder_path, "cut-after-000");
    path(stage, folder_path, ".pending-cut-after-000");
    cut_snapshot(slot, "cut-after", true);
    assert(!exists(stage) && iz_save_snapshot_unconfirmed(target));
    check_payload(target);
    path(mark, target, PENDING_MARK);
    assert(exists(mark));

    assert(iz_snapshot_layered_saves(slot, "0000000000000a04", output, sizeof output) == IZ_SAVE_BACKUP_DONE);
    assert(!iz_save_snapshot_unconfirmed(output));
    path(mark, output, PENDING_MARK);
    assert(!exists(mark));
    time_t when = 0;
    assert(iz_save_snapshot_publication(output, "0000000000000a04-000", &when) && when > 0);
    int retained = 0;
    for (size_t i = 0; i < sizeof prior / sizeof *prior; ++i) {
        if (!exists(prior[i])) continue;
        ++retained;
        check_payload(prior[i]);
    }
    assert(retained < (int)(sizeof prior / sizeof *prior));
    expect_file(preference, keep, sizeof keep - 1);
    expect_file(file, "confirmed-save", 14);
    watched_target = NULL;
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
    test_durability(argv[1]);
    puts("Layered save snapshots: full-tree readback, empty/missing slots, collisions, symlinks, full-card and corruption failures passed");
    puts("Layered save snapshots: staged and final sync faults, proof, no-replace, process cuts and retention passed");
    return 0;
}
