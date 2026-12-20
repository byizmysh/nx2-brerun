#define _POSIX_C_SOURCE 200809L
#include "save_backup.h"
#include "game_layout.h"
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
static const char *removed_guard, *allowed_file_flush;
static const char *change_after_sync, *change_file;
static bool sync_fault_after_rename, target_renamed, fail_file_flush;
static enum { RENAME_NORMAL, RENAME_OCCUPIED, RENAME_CUT_BEFORE, RENAME_CUT_AFTER } rename_fault;
#define SNAPSHOT_SEAL ".brerun-snapshot-seal"
#define LEGACY_PENDING ".brerun-snapshot-pending"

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

// Simulate a single incomplete listing. Later verification and cleanup see
// every entry, as they would if an intermittent read fault cleared.
static const char *fault_directory, *fault_name;
static bool directory_error;
struct dirent *__real_readdir(DIR *);
struct dirent *__wrap_readdir(DIR *dir) {
    struct dirent *entry = __real_readdir(dir);
    if (entry && fault_directory && !strcmp(entry->d_name, fault_name) &&
        fd_names_path(dirfd(dir), fault_directory)) {
        fault_directory = NULL;
        if (directory_error) { errno = EIO; return NULL; }
        return __real_readdir(dir);
    }
    return entry;
}

static void write_file(const char *p, const void *bytes, size_t count);
int __real_fsync(int fd);
int __wrap_fsync(int fd) {
    if (fail_flush) { fail_flush = 0; errno = ENOSPC; return -1; }
    if (fail_file_flush) {
        struct stat st;
        assert(!fstat(fd, &st));
        if (S_ISREG(st.st_mode) && (!allowed_file_flush || !fd_names_path(fd, allowed_file_flush))) {
            fail_file_flush = false;
            errno = ENOSPC;
            return -1;
        }
    }
    if (sync_fault_path && target_renamed == sync_fault_after_rename &&
        (!required_sidecar || !access(required_sidecar, F_OK)) &&
        (!removed_guard || access(removed_guard, F_OK)) && fd_names_path(fd, sync_fault_path)) {
        sync_fault_path = NULL;
        errno = EIO;
        return -1;
    }
    const int rc = __real_fsync(fd);
    if (!rc && corrupt_flush) {
        corrupt_flush = 0;
        assert(pwrite(fd, "!", 1, 0) == 1);
    }
    if (!rc && change_after_sync && fd_names_path(fd, change_after_sync)) {
        change_after_sync = NULL;
        write_file(change_file, "different-save", 14);
    }
    return rc;
}
static void path(char out[512], const char *root, const char *leaf) {
    const int n = snprintf(out, 512, "%s/%s", root, leaf);
    assert(n > 0 && n < 512);
}
static void side_path(char out[512], const char *path, const char *suffix) {
    if (!strcmp(suffix, ".backups")) { assert(iz_game_slot_backups(path,out,512)); return; }
    const int n = snprintf(out, 512, "%s%s", path, suffix);
    assert(n > 0 && n < 512);
}
static void folder(const char *p) { assert(!mkdir(p, 0777)); }
static void write_file(const char *p, const void *bytes, size_t count) {
    FILE *f = fopen(p, "wb"); assert(f);
    assert(fwrite(bytes, 1, count, f) == count); assert(!fclose(f));
}
static const char *retiring;
static unsigned retirement_event;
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
    if (!rc && retiring && !strcmp(retiring,old_path)) {
        retiring = NULL;
        char root[512], child[512];
        if (retirement_event==1) {
            path(child,new_path,"photo");
            write_file(child,"keep",4);
        } else if (retirement_event==2) {
            path(root,new_path,uid);
            path(child,root,"save.bin");
            write_file(child,"different-save",14);
        } else if (retirement_event==4) {
            folder(old_path);
            path(child,old_path,"unrelated");
            write_file(child,"other",5);
        } else {
            side_path(child,old_path,".pin");
            write_file(child,"pinned",6);
        }
    }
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
    if (!strstr(root, "/backups/")) {
        char data[512]; strcpy(data,slot); assert(iz_game_layout_prepare(data));
        assert(iz_game_slot_path(data,1,slot,512)); folder(slot);
    }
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

static void cut_snapshot_with(const char *slot, const char *attempt, bool after_rename, bool prelaunch) {
    const pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        char output[512];
        rename_fault = after_rename ? RENAME_CUT_AFTER : RENAME_CUT_BEFORE;
        if (prelaunch) iz_prepare_prelaunch_snapshot(slot, attempt, output, sizeof output, NULL);
        else iz_snapshot_layered_saves(slot, attempt, output, sizeof output);
        _exit(87);
    }
    int status;
    assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 86);
}

static void cut_snapshot(const char *slot, const char *attempt, bool after_rename) {
    cut_snapshot_with(slot, attempt, after_rename, false);
}

static void test_retention_listing(const char *root) {
    char slot[512], user[512], file[512], backups[512], preference[512], note[512], copies[9][512];
    slot_file(root, "retention-list", slot, user, file);
    side_path(backups, slot, ".backups");
    for (unsigned i = 0; i < 5; ++i)
        assert(iz_snapshot_layered_saves(slot, "0000000000004500", copies[i], 512) == IZ_SAVE_BACKUP_DONE);
    // Ensure the two oldest candidates have deterministic timestamps.
    path(note, copies[0], "user-note");
    write_file(note, "keep this", 9);
    for (unsigned i = 0; i < 2; ++i) {
        struct timespec times[2] = {{100+i, 0}, {100+i, 0}};
        assert(!utimensat(AT_FDCWD, copies[i], times, 0));
    }
    side_path(preference, slot, ".retention");
    const char keep[] = "BreRun duplicates v1 keep=5\n";
    write_file(preference, keep, sizeof keep - 1);

    // One foreign file hidden by a short read must block deletion of the tree.
    fault_directory = copies[0]; fault_name = "user-note";
    assert(iz_snapshot_layered_saves(slot, "0000000000004500", copies[5], 512) == IZ_SAVE_BACKUP_DONE);
    assert(!fault_directory && exists(note));
    expect_file(note, "keep this", 9);
    check_payload(copies[0]);

    // Never choose victims from a partial inventory, even if it still contains
    // enough candidates to trigger trimming. A later healthy pass may retry.
    for (unsigned i = 6; i <= 7; ++i) {
        fault_directory = backups; fault_name = "0000000000004500-000.managed";
        directory_error = i == 7;
        assert(iz_snapshot_layered_saves(slot, "0000000000004500", copies[i], 512) == IZ_SAVE_BACKUP_DONE);
        assert(!fault_directory && exists(copies[1]));
        for (unsigned j = 0; j <= i; ++j) check_payload(copies[j]);
    }
    directory_error = false;
    assert(iz_snapshot_layered_saves(slot, "0000000000004500", copies[8], 512) == IZ_SAVE_BACKUP_DONE);
    assert(!exists(copies[1]));
    check_payload(copies[0]);
    expect_file(note, "keep this", 9);
    check_payload(copies[8]);
    expect_file(file, "confirmed-save", 14);
    puts("PASS retention skips incomplete or failed listings, keeps unknown files and later trims valid duplicates.");
}

static void test_retiring_changes(const char *root) {
    for (unsigned event = 1; event <= 4; ++event) {
        char slot[512], user[512], file[512], preference[512], first[512], next[512], leaf[32], note[512];
        snprintf(leaf,sizeof leaf,"changed-at-retirement-%u",event);
        slot_file(root,leaf,slot,user,file);
        assert(iz_snapshot_layered_saves(slot,"0000000000004600",first,sizeof first)==IZ_SAVE_BACKUP_DONE);
        struct timespec times[2]={{110,0},{110,0}};
        assert(!utimensat(AT_FDCWD,first,times,0));
        for (unsigned i=1;i<5;++i)
            assert(iz_snapshot_layered_saves(slot,"0000000000004600",next,sizeof next)==IZ_SAVE_BACKUP_DONE);
        side_path(preference,slot,".retention");
        const char keep[]="BreRun duplicates v1 keep=5\n";
        write_file(preference,keep,sizeof keep-1);
        retiring=first;
        retirement_event=event;
        assert(iz_snapshot_layered_saves(slot,"0000000000004600",next,sizeof next)==IZ_SAVE_BACKUP_DONE);
        assert(!retiring && exists(first));
        if (event==1) {
            path(note,first,"photo");
            expect_file(note,"keep",4);
            check_payload(first);
        } else if (event==2) {
            char profile[512];
            path(profile,first,uid);path(note,profile,"save.bin");
            expect_file(note,"different-save",14);
        } else if (event==4) {
            char parked[512],backups[512];
            path(note,first,"unrelated");
            expect_file(note,"other",5);
            side_path(backups,slot,".backups");
            path(parked,backups,".retired-0000000000004600-000");
            check_payload(parked);
        } else {
            side_path(note,first,".pin");
            expect_file(note,"pinned",6);
            check_payload(first);
        }
        check_payload(next);
        expect_file(file,"confirmed-save",14);
    }
    puts("PASS retention preserves new files, changed profile data and a new pin during retirement.");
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
    path(staged_mark, stage, SNAPSHOT_SEAL);
    char parent[512]; strcpy(parent,folder_path); *strrchr(parent,'/')=0;
    const char *const before_rename_faults[] = {staged_user, staged_mark, stage, folder_path, parent};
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
        path(mark, target, SNAPSHOT_SEAL);
        assert(exists(mark));
        const bool has_proof = exists(sidecar);
        assert(has_proof == late_faults[i].after_sidecar);
        assert(iz_save_snapshot_unconfirmed(target));
        time_t when = 0;
        assert(iz_save_snapshot_publication(target, name, &when) && !when);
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
    path(mark, stage, SNAPSHOT_SEAL);
    assert(exists(mark));

    path(target, folder_path, "cut-after-000");
    path(stage, folder_path, ".pending-cut-after-000");
    cut_snapshot(slot, "cut-after", true);
    assert(!exists(stage) && iz_save_snapshot_unconfirmed(target));
    check_payload(target);
    path(mark, target, SNAPSHOT_SEAL);
    assert(exists(mark));

    assert(iz_snapshot_layered_saves(slot, "0000000000000a04", output, sizeof output) == IZ_SAVE_BACKUP_DONE);
    assert(!iz_save_snapshot_unconfirmed(output));
    path(mark, output, SNAPSHOT_SEAL);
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

static void pending_snapshot(const char *slot, const char *attempt, char target[512]) {
    char backups[512], name[64], seal[512];
    side_path(backups, slot, ".backups");
    const int n = snprintf(name, sizeof name, "%s-000", attempt);
    assert(n > 0 && n < (int)sizeof name);
    path(target, backups, name);
    watched_target = target;
    cut_snapshot(slot, attempt, true);
    watched_target = NULL;
    check_payload(target);
    path(seal, target, SNAPSHOT_SEAL);
    assert(exists(seal) && iz_save_snapshot_unconfirmed(target));
}

static void test_sealed_confirmation(const char *root) {
    const char attempt[] = "manual-0000000000002001";
    const char name[] = "manual-0000000000002001-000";
    char slot[512], profile[512], live[512], backups[512], snapshot[512], seal[512], record[512], guard[512];
    slot_file(root, "sealed-confirm", slot, profile, live);
    pending_snapshot(slot, attempt, snapshot);
    side_path(backups, slot, ".backups");
    side_path(record, snapshot, ".verified");
    path(seal, snapshot, SNAPSHOT_SEAL);
    path(guard, snapshot, LEGACY_PENDING);
    const char expected_guard[] = "BreRun sealed snapshot guard v1\n";
    expect_file(guard, expected_guard, sizeof expected_guard - 1);
    char copied_profile[512], copied_file[512];
    path(copied_profile, snapshot, uid);
    path(copied_file, copied_profile, "save.bin");
    struct stat created, confirmed;
    assert(!stat(copied_file, &created));

    write_file(live, "different-save", 14);
    target_renamed = sync_fault_after_rename = false;
    sync_fault_path = backups;
    assert(iz_confirm_layered_snapshot(slot, name) == IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED);
    assert(!sync_fault_path && exists(seal) && !exists(record));
    assert(iz_save_snapshot_unconfirmed(snapshot));
    sync_fault_path = backups;
    required_sidecar = record;
    assert(iz_confirm_layered_snapshot(slot, name) == IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED);
    assert(!sync_fault_path && exists(seal) && exists(record));
    assert(iz_save_snapshot_unconfirmed(snapshot));
    time_t when = 0;
    assert(iz_save_snapshot_publication(snapshot, name, &when) && !when);
    required_sidecar = NULL;

    sync_fault_path = snapshot;
    removed_guard = guard;
    assert(iz_confirm_layered_snapshot(slot, name) == IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED);
    assert(!sync_fault_path && !exists(guard) && exists(seal) && exists(record));
    assert(iz_save_snapshot_unconfirmed(snapshot));
    removed_guard = NULL;

    assert(iz_confirm_layered_snapshot(slot, name) == IZ_SAVE_BACKUP_DONE);
    assert(!exists(seal) && !exists(guard) && !iz_save_snapshot_unconfirmed(snapshot));
    assert(iz_save_snapshot_publication(snapshot, name, &when) && when > 0);
    assert(!stat(copied_file, &confirmed) && created.st_dev == confirmed.st_dev && created.st_ino == confirmed.st_ino);
    check_payload(snapshot);
    expect_file(live, "different-save", 14);

    write_file(live, "confirmed-save", 14);
    pending_snapshot(slot, "0000000000002002", snapshot);
    assert(!unlink(live) && !rmdir(profile) && !rmdir(slot));
    assert(iz_confirm_layered_snapshot(slot, "0000000000002002-000") == IZ_SAVE_BACKUP_DONE);
    assert(!exists(slot) && !iz_save_snapshot_unconfirmed(snapshot));
    side_path(record, snapshot, ".managed");
    assert(exists(record));
    check_payload(snapshot);
}

static void test_invalid_seal(const char *root) {
    const char attempt[] = "manual-0000000000002003";
    const char name[] = "manual-0000000000002003-000";
    char slot[512], profile[512], live[512], snapshot[512], seal[512], saved_seal[512], legacy[512], saved_guard[512];
    slot_file(root, "sealed-refusal", slot, profile, live);
    pending_snapshot(slot, attempt, snapshot);
    path(seal, snapshot, SNAPSHOT_SEAL);
    path(legacy, snapshot, LEGACY_PENDING);
    path(saved_seal, root, "original-seal");
    path(saved_guard, root, "original-guard");
    assert(!rename(seal, saved_seal));
    assert(iz_confirm_layered_snapshot(slot, name) == IZ_SAVE_BACKUP_INVALID_SNAPSHOT);
    write_file(seal, "", 0);
    assert(iz_confirm_layered_snapshot(slot, name) == IZ_SAVE_BACKUP_INVALID_SNAPSHOT);
    write_file(seal, "BreRun snapshot", 15);
    assert(iz_confirm_layered_snapshot(slot, name) == IZ_SAVE_BACKUP_INVALID_SNAPSHOT);
    assert(!rename(legacy, saved_guard));
    write_file(legacy, "", 0);
    assert(iz_confirm_layered_snapshot(slot, name) == IZ_SAVE_BACKUP_INVALID_SNAPSHOT);
    expect_file(seal, "BreRun snapshot", 15);
    expect_file(legacy, "", 0);
    assert(!unlink(seal) && !unlink(legacy) && !rename(saved_guard, legacy));
    assert(!symlink(saved_seal, seal));
    assert(iz_confirm_layered_snapshot(slot, name) == IZ_SAVE_BACKUP_INVALID_SNAPSHOT);
    assert(exists(seal));
    assert(!unlink(seal) && !rename(saved_seal, seal));

    char copied_profile[512], copied_file[512], unexpected[512];
    path(copied_profile, snapshot, uid);
    path(copied_file, copied_profile, "save.bin");
    write_file(copied_file, "different-save", 14);
    assert(iz_confirm_layered_snapshot(slot, name) == IZ_SAVE_BACKUP_INVALID_SNAPSHOT);
    expect_file(copied_file, "different-save", 14);
    assert(!unlink(copied_file) && !symlink(live, copied_file));
    assert(iz_confirm_layered_snapshot(slot, name) == IZ_SAVE_BACKUP_INVALID_SNAPSHOT);
    assert(exists(copied_file) && !unlink(copied_file));
    write_file(copied_file, "confirmed-save", 14);
    path(unexpected, snapshot, "foreign-file");
    write_file(unexpected, "foreign", 7);
    assert(iz_confirm_layered_snapshot(slot, name) == IZ_SAVE_BACKUP_INVALID_SNAPSHOT);
    expect_file(unexpected, "foreign", 7);
    assert(!unlink(unexpected));

    char foreign_slot[512], foreign_profile[512], foreign_live[512], foreign_backups[512], moved[512];
    slot_file(root, "sealed-wrong-slot", foreign_slot, foreign_profile, foreign_live);
    side_path(foreign_backups, foreign_slot, ".backups");
    folder(foreign_backups);
    path(moved, foreign_backups, name);
    assert(!rename(snapshot, moved));
    assert(iz_confirm_layered_snapshot(foreign_slot, name) == IZ_SAVE_BACKUP_INVALID_SNAPSHOT);
    check_payload(moved);
    assert(!rename(moved, snapshot));
    char backups[512];
    side_path(backups, slot, ".backups");
    path(moved, backups, "manual-0000000000002003-001");
    assert(!rename(snapshot, moved));
    assert(iz_confirm_layered_snapshot(slot, "manual-0000000000002003-001") == IZ_SAVE_BACKUP_INVALID_SNAPSHOT);
    check_payload(moved);
    assert(!rename(moved, snapshot));

    char foreign_record[512];
    side_path(foreign_record, snapshot, ".verified");
    write_file(foreign_record, "foreign proof", 13);
    assert(iz_confirm_layered_snapshot(slot, name) != IZ_SAVE_BACKUP_DONE);
    expect_file(foreign_record, "foreign proof", 13);
    assert(exists(seal) && iz_save_snapshot_unconfirmed(snapshot));
    assert(!unlink(foreign_record));
    assert(iz_confirm_layered_snapshot(slot, name) == IZ_SAVE_BACKUP_DONE);
    assert(!exists(seal));
    check_payload(snapshot);
    expect_file(live, "confirmed-save", 14);
    expect_file(foreign_live, "confirmed-save", 14);
}

static void test_legacy_confirmation(const char *root) {
    const char name[] = "manual-0000000000002004-000";
    char slot[512], profile[512], live[512], backups[512], snapshot[512], copied_profile[512], copied_file[512], mark[512];
    slot_file(root, "legacy-confirm", slot, profile, live);
    side_path(backups, slot, ".backups");
    folder(backups);
    slot_file(backups, name, snapshot, copied_profile, copied_file);
    path(mark, snapshot, LEGACY_PENDING);
    write_file(mark, "", 0);
    assert(iz_save_snapshot_unconfirmed(snapshot));
    write_file(live, "different-save", 14);
    assert(iz_confirm_layered_snapshot(slot, name) == IZ_SAVE_BACKUP_INVALID_SNAPSHOT);
    check_payload(snapshot);
    expect_file(live, "different-save", 14);
    expect_file(mark, "", 0);
    write_file(live, "confirmed-save", 14);
    char extra[512];
    path(extra, slot, "abcdefabcdefabcdefabcdefabcdefab");
    folder(extra);
    assert(iz_confirm_layered_snapshot(slot, name) == IZ_SAVE_BACKUP_INVALID_SNAPSHOT);
    assert(!rmdir(extra));
    path(extra, snapshot, "unexpected-file");
    write_file(extra, "unchanged", 9);
    assert(iz_confirm_layered_snapshot(slot, name) == IZ_SAVE_BACKUP_INVALID_SNAPSHOT);
    expect_file(extra, "unchanged", 9);
    assert(!unlink(extra));
    write_file(mark, "foreign marker", 14);
    assert(iz_confirm_layered_snapshot(slot, name) == IZ_SAVE_BACKUP_INVALID_SNAPSHOT);
    expect_file(mark, "foreign marker", 14);
    write_file(mark, "", 0);
    assert(iz_confirm_layered_snapshot(slot, name) == IZ_SAVE_BACKUP_DONE);
    assert(!exists(mark) && !iz_save_snapshot_unconfirmed(snapshot));
    check_payload(snapshot);
    expect_file(live, "confirmed-save", 14);
}

static void set_date(const char *path, time_t date) {
    const struct timespec dates[2] = {{.tv_sec = date}, {.tv_sec = date}};
    assert(!utimensat(AT_FDCWD, path, dates, 0));
}

static void test_prelaunch_reuse(const char *root) {
    char slot[512], profile[512], live[512], backups[512], older[512], newest[512], output[512], fresh[512];
    slot_file(root, "prelaunch-reuse", slot, profile, live);
    side_path(backups, slot, ".backups");
    bool reused = true;
    assert(iz_prepare_prelaunch_snapshot(slot, "0000000000003008", older, sizeof older, &reused) == IZ_SAVE_BACKUP_DONE);
    assert(!reused);
    pending_snapshot(slot, "0000000000003002", newest);
    assert(iz_confirm_layered_snapshot(slot, "0000000000003002-000") == IZ_SAVE_BACKUP_DONE);

    char copied_profile[512], copied_file[512], proof[512], older_proof[512];
    path(copied_profile, newest, uid);
    path(copied_file, copied_profile, "save.bin");
    side_path(proof, newest, ".managed");
    side_path(older_proof, older, ".managed");
    set_date(older, 1800000000);
    set_date(newest, 1500000000);
    set_date(older_proof, 1600000000);
    set_date(proof, 1700000000);
    struct stat saved, current, marked, marker;
    assert(!stat(copied_file, &saved) && !stat(proof, &marked));
    path(fresh, backups, "0000000000003003-000");
    watched_target = fresh;
    rename_fault = RENAME_OCCUPIED;
    fail_file_flush = true;
    assert(iz_prepare_prelaunch_snapshot(slot, "0000000000003003", output, sizeof output, &reused) == IZ_SAVE_BACKUP_DONE);
    assert(reused && !strcmp(output, newest) && fail_file_flush && rename_fault == RENAME_OCCUPIED);
    assert(!exists(fresh));
    rename_fault = RENAME_NORMAL;
    watched_target = NULL;
    assert(!stat(copied_file, &current) && saved.st_ino == current.st_ino && saved.st_dev == current.st_dev);
    assert(!stat(proof, &marker) && marked.st_ino == marker.st_ino && marked.st_mtime == marker.st_mtime);
    check_payload(older);
    check_payload(newest);

    set_date(older_proof, 1700000000);
    assert(iz_prepare_prelaunch_snapshot(slot, "0000000000003003", output, sizeof output, &reused) == IZ_SAVE_BACKUP_DONE);
    assert(reused && !strcmp(output, older));
    set_date(older_proof, 1600000000);

    // Both files remain the same size, but their contents require a fresh backup.
    write_file(live, "different-save", 14);
    assert(iz_prepare_prelaunch_snapshot(slot, "0000000000003003", output, sizeof output, &reused) == IZ_SAVE_BACKUP_ERROR);
    assert(!reused && !output[0] && !fail_file_flush && !exists(fresh));
    check_payload(newest);
    expect_file(live, "different-save", 14);
    assert(iz_prepare_prelaunch_snapshot(slot, "0000000000003003", output, sizeof output, &reused) == IZ_SAVE_BACKUP_DONE);
    assert(!reused && !strcmp(output, fresh));
    path(copied_profile, output, uid);
    path(copied_file, copied_profile, "save.bin");
    expect_file(copied_file, "different-save", 14);

    // The newest eligible snapshot now differs even though older copies match.
    write_file(live, "confirmed-save", 14);
    assert(iz_prepare_prelaunch_snapshot(slot, "0000000000003004", output, sizeof output, &reused) == IZ_SAVE_BACKUP_DONE);
    assert(!reused && strcmp(output, older) && strcmp(output, newest));
    check_payload(output);
}

static void test_prelaunch_roster_and_tree(const char *root) {
    static const char second_uid[] = "abcdefabcdefabcdefabcdefabcdefab";
    char slot[512], profile[512], live[512], original[512], second[512], output[512];
    slot_file(root, "prelaunch-roster", slot, profile, live);
    bool reused;
    assert(iz_prepare_prelaunch_snapshot(slot, "0000000000003101", original, sizeof original, &reused) == IZ_SAVE_BACKUP_DONE);
    assert(!reused);
    path(second, slot, second_uid);
    folder(second);
    assert(iz_prepare_prelaunch_snapshot(slot, "0000000000003102", output, sizeof output, &reused) == IZ_SAVE_BACKUP_DONE);
    assert(!reused && strcmp(output, original));
    path(second, output, second_uid);
    assert(exists(second));
    char path_before[512];
    strcpy(path_before, output);
    path(second, profile, "empty-chapter");
    folder(second);
    assert(iz_prepare_prelaunch_snapshot(slot, "0000000000003103", output, sizeof output, &reused) == IZ_SAVE_BACKUP_DONE);
    assert(!reused && strcmp(output, path_before));
    char copied_profile[512], copied_dir[512];
    path(copied_profile, output, uid);
    path(copied_dir, copied_profile, "empty-chapter");
    assert(exists(copied_dir));
    set_date(live, 1500000000); // Metadata alone does not determine equality.
    assert(iz_prepare_prelaunch_snapshot(slot, "0000000000003104", path_before, sizeof path_before, &reused) == IZ_SAVE_BACKUP_DONE);
    assert(reused && !strcmp(path_before, output));
}

static void test_prelaunch_ineligible(const char *root) {
    char slot[512], profile[512], live[512], backups[512], pending[512], legacy[512], foreign[512], manual[512];
    char other_slot[512], other_profile[512], other_file[512], other_copy[512];
    char old_profile[512], old_save[512], proof[512], foreign_proof[512], output[512], fresh[512];
    slot_file(root, "prelaunch-ineligible", slot, profile, live);
    side_path(backups, slot, ".backups");
    pending_snapshot(slot, "0000000000003201", pending);
    side_path(proof, pending, ".managed");
    const char auto_proof[] = "BreRun automatic snapshot v1\n";
    write_file(proof, auto_proof, sizeof auto_proof - 1);
    char pending_seal[512];
    path(pending_seal, pending, SNAPSHOT_SEAL);
    write_file(pending_seal, "broken seal", 11);
    assert(iz_save_snapshot_unconfirmed(pending));
    slot_file(backups, "0000000000003202-000", legacy, old_profile, old_save);
    slot_file(backups, "0000000000003203-000", foreign, old_profile, old_save);
    side_path(foreign_proof, foreign, ".managed");
    write_file(foreign_proof, "foreign proof", 13);
    assert(iz_snapshot_layered_saves(slot, "manual-0000000000003204", manual, sizeof manual) == IZ_SAVE_BACKUP_DONE);
    slot_file(root, "other-prelaunch-slot", other_slot, other_profile, other_file);
    assert(iz_snapshot_layered_saves(other_slot, "0000000000003205", other_copy, sizeof other_copy) == IZ_SAVE_BACKUP_DONE);

    bool reused = true;
    path(fresh, backups, "0000000000003206-000");
    fail_flush = 1;
    assert(iz_prepare_prelaunch_snapshot(slot, "0000000000003206", output, sizeof output, &reused) == IZ_SAVE_BACKUP_ERROR);
    assert(!reused && !output[0] && !fail_flush && !exists(fresh));
    assert(iz_prepare_prelaunch_snapshot(slot, "0000000000003206", output, sizeof output, &reused) == IZ_SAVE_BACKUP_DONE);
    assert(!reused && !strcmp(output, fresh));
    assert(iz_save_snapshot_unconfirmed(pending));
    check_payload(pending);
    check_payload(legacy);
    check_payload(foreign);
    check_payload(manual);
    check_payload(other_copy);
    expect_file(foreign_proof, "foreign proof", 13);
    expect_file(pending_seal, "broken seal", 11);

    assert(iz_snapshot_layered_saves(slot, "manual-0000000000003207", output, sizeof output) == IZ_SAVE_BACKUP_DONE);
    assert(strcmp(output, fresh) && strcmp(output, manual));
    check_payload(output);
}

typedef struct {
    char backups[512], stage[512], target[512], seal[512], guard[512], proof[512], file[512];
} PreparedSnapshot;

static void prepared_paths(PreparedSnapshot *p, const char *slot, const char *attempt) {
    char name[64], hidden[80], profile[512];
    const int n = snprintf(name, sizeof name, "%s-000", attempt);
    assert(n > 0 && n < (int)sizeof name);
    const int m = snprintf(hidden, sizeof hidden, ".pending-%s", name);
    assert(m > 0 && m < (int)sizeof hidden);
    side_path(p->backups, slot, ".backups");
    path(p->stage, p->backups, hidden);
    path(p->target, p->backups, name);
    path(p->seal, p->stage, SNAPSHOT_SEAL);
    path(p->guard, p->stage, LEGACY_PENDING);
    side_path(p->proof, p->target, ".managed");
    path(profile, p->stage, uid);
    path(p->file, profile, "save.bin");
}

static void expect_sealed_stage(const PreparedSnapshot *p) {
    const char guard[] = "BreRun sealed snapshot guard v1\n";
    assert(exists(p->seal));
    expect_file(p->guard, guard, sizeof guard - 1);
    check_payload(p->stage);
}

static void cut_preparation(const char *slot, const char *attempt, PreparedSnapshot *p, bool prelaunch) {
    prepared_paths(p, slot, attempt);
    watched_target = p->target;
    cut_snapshot_with(slot, attempt, false, prelaunch);
    watched_target = NULL;
    assert(!exists(p->target));
    expect_sealed_stage(p);
}

static void test_prelaunch_resume(const char *root) {
    char slot[512], profile[512], live[512], out[512];
    PreparedSnapshot p;
    slot_file(root, "resume-prelaunch", slot, profile, live);
    cut_preparation(slot, "0000000000004001", &p, false);
    struct stat saved, published;
    assert(!stat(p.file, &saved));
    watched_target = p.target;
    bool reused = true;
    target_renamed = sync_fault_after_rename = false;
    sync_fault_path = p.backups;
    assert(iz_prepare_prelaunch_snapshot(slot, "0000000000004002", out, sizeof out, &reused) == IZ_SAVE_BACKUP_ERROR);
    assert(!reused && !out[0] && !sync_fault_path && !exists(p.target));
    expect_sealed_stage(&p);

    fail_file_flush = true;
    allowed_file_flush = p.proof;
    assert(iz_prepare_prelaunch_snapshot(slot, "0000000000004002", out, sizeof out, &reused) == IZ_SAVE_BACKUP_DONE);
    assert(reused && !strcmp(out, p.target) && target_renamed && fail_file_flush);
    fail_file_flush = false;
    allowed_file_flush = NULL;
    watched_target = NULL;
    assert(!exists(p.stage) && exists(p.proof) && !iz_save_snapshot_unconfirmed(out));
    char copy_profile[512], copy[512];
    path(copy_profile, out, uid);
    path(copy, copy_profile, "save.bin");
    assert(!stat(copy, &published) && saved.st_ino == published.st_ino && saved.st_dev == published.st_dev);
    expect_file(copy, "confirmed-save", 14);
    expect_file(live, "confirmed-save", 14);

    PreparedSnapshot later;
    cut_preparation(slot, "0000000000004003", &later, false);
    assert(iz_prepare_prelaunch_snapshot(slot, "0000000000004004", out, sizeof out, &reused) == IZ_SAVE_BACKUP_DONE);
    assert(reused && !strcmp(out, p.target) && !exists(later.target));
    expect_sealed_stage(&later);

    slot_file(root, "resume-late-commit", slot, profile, live);
    cut_preparation(slot, "0000000000004005", &p, true);
    watched_target = p.target;
    target_renamed = false;
    sync_fault_after_rename = true;
    sync_fault_path = p.backups;
    assert(iz_prepare_prelaunch_snapshot(slot, "0000000000004006", out, sizeof out, &reused) ==
           IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED);
    assert(!reused && !strcmp(out, p.target) && target_renamed && !sync_fault_path);
    assert(!exists(p.stage) && !exists(p.proof) && iz_save_snapshot_unconfirmed(out));
    check_payload(out);
    watched_target = NULL;
    assert(iz_confirm_layered_snapshot(slot, "0000000000004005-000") == IZ_SAVE_BACKUP_DONE);
    assert(!iz_save_snapshot_unconfirmed(out));
}

static void test_prelaunch_resume_collisions(const char *root) {
    char slot[512], profile[512], live[512], out[512], race_file[512];
    PreparedSnapshot occupied, sibling, fresh;
    slot_file(root, "resume-collisions", slot, profile, live);
    cut_preparation(slot, "0000000000004101", &occupied, false);
    watched_target = occupied.target;
    rename_fault = RENAME_OCCUPIED;
    bool reused = true;
    assert(iz_prepare_prelaunch_snapshot(slot, "0000000000004102", out, sizeof out, &reused) == IZ_SAVE_BACKUP_ERROR);
    assert(!reused && !out[0] && rename_fault == RENAME_NORMAL);
    watched_target = NULL;
    path(race_file, occupied.target, "original");
    expect_file(race_file, "foreign snapshot", 16);
    expect_sealed_stage(&occupied);

    cut_preparation(slot, "0000000000004103", &sibling, false);
    write_file(sibling.proof, "foreign proof", 13);
    prepared_paths(&fresh, slot, "0000000000004104");
    assert(iz_prepare_prelaunch_snapshot(slot, "0000000000004104", out, sizeof out, &reused) == IZ_SAVE_BACKUP_DONE);
    assert(!reused && !strcmp(out, fresh.target));
    assert(!exists(sibling.target));
    expect_file(sibling.proof, "foreign proof", 13);
    expect_file(race_file, "foreign snapshot", 16);
    expect_sealed_stage(&occupied);
    expect_sealed_stage(&sibling);
    check_payload(out);
}

static void test_prelaunch_preparation_errors(const char *root) {
    char slot[512], profile[512], live[512], out[512], race_file[512];
    PreparedSnapshot p;
    const char first[] = "0000000000004201";
    slot_file(root, "prepare-interrupted-auto", slot, profile, live);
    prepared_paths(&p, slot, first);
    watched_target = p.target;
    target_renamed = sync_fault_after_rename = false;
    sync_fault_path = p.guard;
    bool reused = true;
    assert(iz_prepare_prelaunch_snapshot(slot, first, out, sizeof out, &reused) == IZ_SAVE_BACKUP_ERROR);
    assert(!reused && !out[0] && !sync_fault_path && !exists(p.stage) && !exists(p.target));
    sync_fault_path = p.backups;
    assert(iz_prepare_prelaunch_snapshot(slot, first, out, sizeof out, &reused) == IZ_SAVE_BACKUP_ERROR);
    assert(!reused && !out[0] && !sync_fault_path && !exists(p.target));
    expect_sealed_stage(&p);

    assert(iz_snapshot_layered_saves(slot, "manual-0000000000004202", out, sizeof out) == IZ_SAVE_BACKUP_DONE);
    assert(strcmp(out, p.target) && !exists(p.target));
    expect_sealed_stage(&p);
    assert(iz_prepare_prelaunch_snapshot(slot, "0000000000004203", out, sizeof out, &reused) == IZ_SAVE_BACKUP_DONE);
    assert(reused && !strcmp(out, p.target));
    watched_target = NULL;

    const char second[] = "0000000000004204";
    slot_file(root, "prepare-failed-auto-rename", slot, profile, live);
    prepared_paths(&p, slot, second);
    watched_target = p.target;
    rename_fault = RENAME_OCCUPIED;
    assert(iz_prepare_prelaunch_snapshot(slot, second, out, sizeof out, &reused) == IZ_SAVE_BACKUP_ERROR);
    assert(!reused && !out[0] && rename_fault == RENAME_NORMAL);
    watched_target = NULL;
    path(race_file, p.target, "original");
    expect_file(race_file, "foreign snapshot", 16);
    expect_sealed_stage(&p);
}

static void test_prelaunch_refuses_bad_stages(const char *root) {
    enum Refusal { BAD_SEAL, BAD_GUARD, UNSEALED, FOREIGN_FILE, WRONG_SLOT, WRONG_NAME, EDITED_STAGE, EDITED_SLOT, EXTRA_PROFILE };
    static const struct { const char *dir; enum Refusal reason; } cases[] = {
        {"resume-bad-seal", BAD_SEAL}, {"resume-bad-guard", BAD_GUARD}, {"resume-unsealed", UNSEALED},
        {"resume-extra-file", FOREIGN_FILE}, {"resume-wrong-slot", WRONG_SLOT}, {"resume-wrong-name", WRONG_NAME},
        {"resume-edited-stage", EDITED_STAGE}, {"resume-edited-slot", EDITED_SLOT}, {"resume-extra-profile", EXTRA_PROFILE},
    };
    const char attempt[] = "0000000000004301";
    for (size_t i = 0; i < sizeof cases / sizeof *cases; ++i) {
        char slot[512], profile[512], live[512], out[512], extra[512];
        PreparedSnapshot p, fresh;
        slot_file(root, cases[i].dir, slot, profile, live);
        const enum Refusal reason = cases[i].reason;
        if (reason == WRONG_SLOT) {
            char other[512], other_profile[512], other_file[512];
            PreparedSnapshot moved;
            slot_file(root, "resume-source-slot", other, other_profile, other_file);
            cut_preparation(other, attempt, &moved, false);
            prepared_paths(&p, slot, attempt);
            folder(p.backups);
            assert(!rename(moved.stage, p.stage));
        } else if (reason == WRONG_NAME) {
            PreparedSnapshot moved;
            cut_preparation(slot, "0000000000004300", &moved, false);
            prepared_paths(&p, slot, attempt);
            assert(!rename(moved.stage, p.stage));
        } else {
            cut_preparation(slot, attempt, &p, false);
        }
        path(extra, p.stage, "foreign-file");
        switch (reason) {
            case BAD_SEAL: write_file(p.seal, "broken seal", 11); break;
            case BAD_GUARD: write_file(p.guard, "foreign guard", 13); break;
            case UNSEALED: assert(!unlink(p.seal) && !unlink(p.guard)); break;
            case FOREIGN_FILE: write_file(extra, "foreign", 7); break;
            case EDITED_STAGE: write_file(p.file, "different-save", 14); break;
            case EDITED_SLOT: write_file(live, "different-save", 14); break;
            case EXTRA_PROFILE:
                path(extra, slot, "abcdefabcdefabcdefabcdefabcdefab");
                folder(extra);
                break;
            case WRONG_SLOT:
            case WRONG_NAME: break;
        }
        struct stat original, current;
        assert(!stat(p.file, &original));
        prepared_paths(&fresh, slot, "0000000000004302");
        bool reused = true;
        assert(iz_prepare_prelaunch_snapshot(slot, "0000000000004302", out, sizeof out, &reused) == IZ_SAVE_BACKUP_DONE);
        assert(!reused && !strcmp(out, fresh.target) && !exists(p.target));
        assert(!stat(p.file, &current) && original.st_ino == current.st_ino && original.st_dev == current.st_dev);
        expect_file(p.file, reason == EDITED_STAGE ? "different-save" : "confirmed-save", 14);
        if (reason == BAD_SEAL) expect_file(p.seal, "broken seal", 11);
        if (reason == BAD_GUARD) expect_file(p.guard, "foreign guard", 13);
        if (reason == UNSEALED) assert(!exists(p.seal) && !exists(p.guard));
        if (reason == FOREIGN_FILE) expect_file(extra, "foreign", 7);
        if (reason == EDITED_SLOT) {
            char saved_profile[512], saved_file[512];
            path(saved_profile, out, uid);
            path(saved_file, saved_profile, "save.bin");
            expect_file(saved_file, "different-save", 14);
        } else check_payload(out);
        if (reason == EXTRA_PROFILE) {
            path(extra, out, "abcdefabcdefabcdefabcdefabcdefab");
            assert(exists(extra));
        }
    }
}

static void test_prelaunch_resume_revalidates(const char *root) {
    const char *const names[] = {"resume-change-slot-on-sync", "resume-change-stage-on-sync"};
    for (size_t i = 0; i < sizeof names / sizeof *names; ++i) {
        char slot[512], profile[512], live[512], out[512];
        PreparedSnapshot p;
        slot_file(root, names[i], slot, profile, live);
        cut_preparation(slot, "0000000000004401", &p, false);
        change_after_sync = p.stage;
        change_file = i ? p.file : live;
        bool reused = true;
        assert(iz_prepare_prelaunch_snapshot(slot, "0000000000004402", out, sizeof out, &reused) == IZ_SAVE_BACKUP_ERROR);
        assert(!change_after_sync && !reused && !out[0] && !exists(p.target));
        expect_file(change_file, "different-save", 14);
        expect_file(i ? live : p.file, "confirmed-save", 14);
        assert(exists(p.seal) && exists(p.guard));
        change_file = NULL;
    }
}

static void test_prelaunch_confirms_visible(const char *root) {
    char slot[512], profile[512], live[512], out[512], confirmed[512], confirmed_proof[512];
    PreparedSnapshot visible, hidden, fresh;
    slot_file(root, "visible-pending-priority", slot, profile, live);
    assert(iz_snapshot_layered_saves(slot, "0000000000005001", confirmed, sizeof confirmed) == IZ_SAVE_BACKUP_DONE);
    prepared_paths(&visible, slot, "0000000000005002");
    pending_snapshot(slot, "0000000000005002", visible.target);
    cut_preparation(slot, "0000000000005003", &hidden, false);
    prepared_paths(&fresh, slot, "0000000000005004");

    char seal[512], guard[512], copy_profile[512], copy[512];
    path(seal, visible.target, SNAPSHOT_SEAL);
    path(guard, visible.target, LEGACY_PENDING);
    path(copy_profile, visible.target, uid);
    path(copy, copy_profile, "save.bin");
    struct stat saved, current;
    assert(!stat(copy, &saved));
    bool reused;
    assert(iz_prepare_prelaunch_snapshot(slot, "0000000000005004", out, sizeof out, &reused) == IZ_SAVE_BACKUP_DONE);
    assert(reused && !strcmp(out, confirmed) && !exists(fresh.target));
    assert(iz_save_snapshot_unconfirmed(visible.target) && !exists(visible.proof));
    expect_sealed_stage(&hidden);
    side_path(confirmed_proof, confirmed, ".managed");
    assert(!unlink(confirmed_proof));

    target_renamed = sync_fault_after_rename = false;
    sync_fault_path = visible.backups;
    assert(iz_prepare_prelaunch_snapshot(slot, "0000000000005004", out, sizeof out, &reused) ==
           IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED);
    assert(!reused && !sync_fault_path && !strcmp(out, visible.target) && !exists(visible.proof));
    assert(exists(guard) && exists(seal) && iz_save_snapshot_unconfirmed(out));

    sync_fault_path = visible.backups;
    required_sidecar = visible.proof;
    assert(iz_prepare_prelaunch_snapshot(slot, "0000000000005004", out, sizeof out, &reused) ==
           IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED);
    assert(!reused && !sync_fault_path && !strcmp(out, visible.target) && exists(visible.proof));
    assert(exists(guard) && exists(seal) && iz_save_snapshot_unconfirmed(out));
    required_sidecar = NULL;

    sync_fault_path = visible.target;
    removed_guard = guard;
    assert(iz_prepare_prelaunch_snapshot(slot, "0000000000005004", out, sizeof out, &reused) ==
           IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED);
    assert(!reused && !sync_fault_path && !strcmp(out, visible.target) && exists(visible.proof));
    assert(!exists(guard) && exists(seal) && iz_save_snapshot_unconfirmed(out));
    removed_guard = NULL;

    watched_target = fresh.target;
    rename_fault = RENAME_OCCUPIED;
    fail_file_flush = true;
    assert(iz_prepare_prelaunch_snapshot(slot, "0000000000005004", out, sizeof out, &reused) == IZ_SAVE_BACKUP_DONE);
    assert(reused && !strcmp(out, visible.target) && fail_file_flush && rename_fault == RENAME_OCCUPIED);
    rename_fault = RENAME_NORMAL;
    watched_target = NULL;
    fail_file_flush = false;
    assert(!exists(guard) && !exists(seal) && !iz_save_snapshot_unconfirmed(out));
    assert(!exists(fresh.target) && !exists(fresh.stage) && !exists(hidden.target));
    assert(!stat(copy, &current) && saved.st_ino == current.st_ino && saved.st_dev == current.st_dev);
    expect_sealed_stage(&hidden);
    check_payload(confirmed);
    check_payload(out);
    expect_file(live, "confirmed-save", 14);
}

static void test_prelaunch_confirms_visible_legacy(const char *root) {
    static const char second_uid[] = "abcdefabcdefabcdefabcdefabcdefab";
    char slot[512], profile[512], live[512], out[512], visible[512], copied_profile[512], copy[512], pending[512];
    char second_live[512], second_copy[512], chapter[512];
    PreparedSnapshot paths, fresh;
    slot_file(root, "visible-legacy-exact", slot, profile, live);
    prepared_paths(&paths, slot, "0000000000005101");
    prepared_paths(&fresh, slot, "0000000000005102");
    folder(paths.backups);
    slot_file(paths.backups, "0000000000005101-000", visible, copied_profile, copy);
    path(second_live, slot, second_uid);
    path(second_copy, visible, second_uid);
    folder(second_live);
    folder(second_copy);
    path(chapter, second_live, "empty-chapter");
    folder(chapter);
    path(chapter, second_copy, "empty-chapter");
    folder(chapter);
    path(pending, visible, LEGACY_PENDING);
    write_file(pending, "", 0);
    struct stat saved, current;
    assert(!stat(copy, &saved));

    fail_file_flush = true;
    allowed_file_flush = paths.proof;
    bool reused = false;
    assert(iz_prepare_prelaunch_snapshot(slot, "0000000000005102", out, sizeof out, &reused) == IZ_SAVE_BACKUP_DONE);
    assert(reused && !strcmp(out, visible) && fail_file_flush);
    fail_file_flush = false;
    allowed_file_flush = NULL;
    assert(!exists(pending) && exists(paths.proof) && !iz_save_snapshot_unconfirmed(out));
    assert(!exists(fresh.target) && !exists(fresh.stage));
    assert(!stat(copy, &current) && saved.st_ino == current.st_ino && saved.st_dev == current.st_dev);
    assert(exists(chapter));
    check_payload(out);
    expect_file(live, "confirmed-save", 14);
}

static void test_prelaunch_refuses_bad_visible(const char *root) {
    enum Refusal { MANUAL, WRONG_SLOT, STALE, TAMPERED, NO_GUARD, BAD_GUARD, FOREIGN_PROOF, LEGACY_STALE, LEGACY_ROSTER };
    static const struct { const char *dir; enum Refusal reason; } cases[] = {
        {"visible-pending-manual", MANUAL}, {"visible-pending-wrong-slot", WRONG_SLOT},
        {"visible-pending-stale", STALE}, {"visible-pending-tampered", TAMPERED},
        {"visible-pending-no-guard", NO_GUARD}, {"visible-pending-bad-guard", BAD_GUARD},
        {"visible-pending-foreign-proof", FOREIGN_PROOF}, {"visible-pending-legacy-stale", LEGACY_STALE},
        {"visible-pending-legacy-roster", LEGACY_ROSTER},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; ++i) {
        char slot[512], profile[512], live[512], out[512], copy_profile[512], copy[512], guard[512], extra[512];
        PreparedSnapshot p, fresh;
        const enum Refusal reason = cases[i].reason;
        const char *const attempt = reason == MANUAL ? "manual-0000000000005201" : "0000000000005201";
        slot_file(root, cases[i].dir, slot, profile, live);
        prepared_paths(&p, slot, attempt);
        if (reason == WRONG_SLOT) {
            char other[512], other_profile[512], other_file[512], other_visible[512];
            slot_file(root, "visible-pending-original-slot", other, other_profile, other_file);
            pending_snapshot(other, attempt, other_visible);
            folder(p.backups);
            assert(!rename(other_visible, p.target));
        } else if (reason == LEGACY_STALE || reason == LEGACY_ROSTER) {
            folder(p.backups);
            slot_file(p.backups, "0000000000005201-000", p.target, copy_profile, copy);
            path(guard, p.target, LEGACY_PENDING);
            write_file(guard, "", 0);
        } else {
            pending_snapshot(slot, attempt, p.target);
        }
        path(copy_profile, p.target, uid);
        path(copy, copy_profile, "save.bin");
        path(guard, p.target, LEGACY_PENDING);
        switch (reason) {
            case MANUAL: side_path(p.proof, p.target, ".verified"); break;
            case STALE:
            case LEGACY_STALE: write_file(live, "different-save", 14); break;
            case TAMPERED: write_file(copy, "different-save", 14); break;
            case NO_GUARD: assert(!unlink(guard)); break;
            case BAD_GUARD: write_file(guard, "foreign guard", 13); break;
            case FOREIGN_PROOF: write_file(p.proof, "foreign proof", 13); break;
            case LEGACY_ROSTER:
                path(extra, slot, "abcdefabcdefabcdefabcdefabcdefab");
                folder(extra);
                break;
            case WRONG_SLOT: break;
        }
        struct stat original, current;
        assert(!stat(copy, &original));
        prepared_paths(&fresh, slot, "0000000000005202");
        PreparedSnapshot hidden;
        if (reason == FOREIGN_PROOF) cut_preparation(slot, "0000000000005203", &hidden, false);
        bool reused = true;
        assert(iz_prepare_prelaunch_snapshot(slot, "0000000000005202", out, sizeof out, &reused) == IZ_SAVE_BACKUP_DONE);
        assert(iz_save_snapshot_unconfirmed(p.target));
        assert(!stat(copy, &current) && original.st_ino == current.st_ino && original.st_dev == current.st_dev);
        expect_file(copy, reason == TAMPERED ? "different-save" : "confirmed-save", 14);
        if (reason == FOREIGN_PROOF) {
            assert(reused && !strcmp(out, hidden.target) && !exists(fresh.target));
            expect_file(p.proof, "foreign proof", 13);
        } else {
            assert(!reused && !strcmp(out, fresh.target) && !exists(p.proof));
        }
        if (reason == BAD_GUARD) expect_file(guard, "foreign guard", 13);
        if (reason == NO_GUARD) assert(!exists(guard));
        if (reason == LEGACY_STALE || reason == LEGACY_ROSTER) expect_file(guard, "", 0);
        expect_file(live, reason == STALE || reason == LEGACY_STALE ? "different-save" : "confirmed-save", 14);
    }
}

static void test_prelaunch_visible_revalidates(const char *root) {
    static const struct { const char *dir; bool legacy, mutate_copy; } cases[] = {
        {"visible-change-live", false, false}, {"visible-change-copy", false, true},
        {"visible-legacy-change-live", true, false}, {"visible-legacy-change-copy", true, true},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; ++i) {
        char slot[512], profile[512], live[512], out[512], copy_profile[512], copy[512], guard[512];
        PreparedSnapshot p, fresh;
        slot_file(root, cases[i].dir, slot, profile, live);
        prepared_paths(&p, slot, "0000000000005301");
        prepared_paths(&fresh, slot, "0000000000005302");
        if (cases[i].legacy) {
            folder(p.backups);
            slot_file(p.backups, "0000000000005301-000", p.target, copy_profile, copy);
            path(guard, p.target, LEGACY_PENDING);
            write_file(guard, "", 0);
        } else {
            pending_snapshot(slot, "0000000000005301", p.target);
        }
        path(copy_profile, p.target, uid);
        path(copy, copy_profile, "save.bin");
        change_after_sync = p.target;
        change_file = cases[i].mutate_copy ? copy : live;
        bool reused = true;
        IzSaveBackupResult status = iz_prepare_prelaunch_snapshot(slot, "0000000000005302", out, sizeof out, &reused);
        assert(status == IZ_SAVE_BACKUP_INVALID_SNAPSHOT || status == IZ_SAVE_BACKUP_ERROR);
        assert(!change_after_sync && !reused && !out[0] && iz_save_snapshot_unconfirmed(p.target));
        assert(!exists(p.proof) && !exists(fresh.target) && !exists(fresh.stage));
        expect_file(change_file, "different-save", 14);
        expect_file(cases[i].mutate_copy ? live : copy, "confirmed-save", 14);
        change_file = NULL;
    }
}

int main(int argc, char **argv) {
    assert(argc == 2); folder(argv[1]);
    char slot[512], user[512], file[512], output[512], backup[512], other[512];
    path(other, argv[1], "missing"); folder(other); assert(iz_game_layout_prepare(other));
    assert(iz_game_slot_path(other,1,slot,sizeof slot));
    assert(iz_snapshot_layered_saves(slot, "attempt", output, sizeof output) == IZ_SAVE_BACKUP_EMPTY);
    assert(!*output);
    bool reused = true;
    assert(iz_prepare_prelaunch_snapshot(slot, "0000000000003000", output, sizeof output, &reused) == IZ_SAVE_BACKUP_EMPTY);
    assert(!reused && !*output);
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
    assert(iz_game_slot_backups(slot,backup,sizeof backup));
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
    test_retention_listing(argv[1]);
    test_retiring_changes(argv[1]);
    test_durability(argv[1]);
    test_sealed_confirmation(argv[1]);
    test_invalid_seal(argv[1]);
    test_legacy_confirmation(argv[1]);
    test_prelaunch_reuse(argv[1]);
    test_prelaunch_roster_and_tree(argv[1]);
    test_prelaunch_ineligible(argv[1]);
    test_prelaunch_resume(argv[1]);
    test_prelaunch_resume_collisions(argv[1]);
    test_prelaunch_preparation_errors(argv[1]);
    test_prelaunch_refuses_bad_stages(argv[1]);
    test_prelaunch_resume_revalidates(argv[1]);
    test_prelaunch_confirms_visible(argv[1]);
    test_prelaunch_confirms_visible_legacy(argv[1]);
    test_prelaunch_refuses_bad_visible(argv[1]);
    test_prelaunch_visible_revalidates(argv[1]);
    puts("Layered save snapshots: full-tree readback, empty/missing slots, collisions, symlinks, full-card and corruption failures passed");
    puts("Layered save snapshots: staged and final sync faults, proof, no-replace, process cuts and retention passed");
    puts("Layered save snapshots: sealed and v166 confirmation, repeated commit faults, changed source, malformed proof and foreign bytes passed");
    puts("Layered save snapshots: pre-launch reuse, newest verified copy, same-size changes, roster, empty directories, ENOSPC and ineligible candidates passed");
    puts("Layered save snapshots: sealed preparation cuts and reuse, commit faults, collisions, tampering and revalidation passed");
    puts("Layered save snapshots: visible pending priority, sealed and legacy confirmation, repeat failures, exclusions and mandatory revalidation passed");
    return 0;
}
