#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "save_backup.h"
#include "settings.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef __SWITCH__
#include <switch.h>
#endif

enum { PATH_SIZE = 512, BUFFER_SIZE = 64 * 1024, MAX_DEPTH = 64 };

static bool join(char out[PATH_SIZE], const char *parent, const char *name) {
    if (!*name || !strcmp(name, ".") || !strcmp(name, "..") || name[strcspn(name, "/\\:")])
        return false;
    const int n = snprintf(out, PATH_SIZE, "%s/%s", parent, name);
    return n > 0 && n < PATH_SIZE;
}

static bool copy_file(const char *source, const char *target, unsigned char *buffer) {
    FILE *in = fopen(source, "rb");
    if (!in) return false;
    FILE *out = fopen(target, "wb");
    bool ok = out != NULL;
    while (ok) {
        const size_t count = fread(buffer, 1, BUFFER_SIZE, in);
        ok = !ferror(in) && fwrite(buffer, 1, count, out) == count;
        if (count < BUFFER_SIZE) break;
    }
    if (out) {
        if (ok) ok = !fflush(out) && !fsync(fileno(out));
        if (fclose(out)) ok = false;
    }
    fclose(in);
    return ok;
}

/* A missing target means cleaning up this attempt's temporary directory. */
static bool walk(const char *source, const char *target, unsigned char *buffer, unsigned depth, bool *has_files) {
    if (!depth) return false;
    DIR *dir = opendir(source);
    if (!dir) return false;
    bool ok = true;
    while (ok) {
        errno = 0;
        const struct dirent *entry = readdir(dir);
        if (!entry) {
            ok = errno == 0;
            break;
        }
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        char from[PATH_SIZE], to[PATH_SIZE];
        struct stat status;
        if (!join(from, source, entry->d_name) || lstat(from, &status) ||
            (target && !join(to, target, entry->d_name))) {
            ok = false;
            break;
        }
        if (S_ISDIR(status.st_mode)) {
            ok = target ? depth > 1 && !mkdir(to, 0777) && walk(from, to, buffer, depth - 1, has_files) :
                walk(from, NULL, NULL, depth - 1, NULL) && !rmdir(from);
        } else if (target) {
            ok = S_ISREG(status.st_mode) && copy_file(from, to, buffer);
            if (ok) *has_files = true;
        } else ok = !unlink(from);
    }
    if (closedir(dir)) ok = false;
    return ok;
}

IzSaveBackupResult iz_backup_saves(const char *self, uint64_t title, char label[IZ_SAVE_BACKUP_LABEL_SIZE]) {
    char source[PATH_SIZE], folder[PATH_SIZE], target[PATH_SIZE], stage[PATH_SIZE];
    struct stat st;
    label[0] = '\0';
    if (!iz_game_save_path(self, title, source, sizeof(source))) return IZ_SAVE_BACKUP_ERROR;
    if (lstat(source, &st)) return errno == ENOENT ? IZ_SAVE_BACKUP_EMPTY : IZ_SAVE_BACKUP_ERROR;
    if (!S_ISDIR(st.st_mode) ||
        !iz_game_data_path(self, title, folder, sizeof(folder) - sizeof("/backups") + 1)) return IZ_SAVE_BACKUP_ERROR;
    strcat(folder, "/backups");
    if (mkdir(folder, 0777) && (errno != EEXIST || lstat(folder, &st) || !S_ISDIR(st.st_mode)))
        return IZ_SAVE_BACKUP_ERROR;

    const time_t now = time(NULL);
    struct tm utc;
    char date[24];
    if (!gmtime_r(&now, &utc) || !strftime(date, sizeof(date), "%Y%m%d-%H%M%S", &utc)) return IZ_SAVE_BACKUP_ERROR;
    for (unsigned i = 0; i < 1000; ++i) {
        char name[IZ_SAVE_BACKUP_LABEL_SIZE], pending[48];
        snprintf(name, sizeof(name), "%s-%03u", date, i);
        snprintf(pending, sizeof(pending), ".pending-%s", name);
        if (!join(target, folder, name) || !join(stage, folder, pending)) return IZ_SAVE_BACKUP_ERROR;
        if (mkdir(stage, 0777)) {
            if (errno == EEXIST) continue;
            return IZ_SAVE_BACKUP_ERROR;
        }
        if (!lstat(target, &st)) {
            rmdir(stage);
            continue;
        }
        if (errno != ENOENT) {
            rmdir(stage);
            return IZ_SAVE_BACKUP_ERROR;
        }
        unsigned char *buffer = malloc(BUFFER_SIZE);
        bool has_files = false;
        const bool copied = buffer && walk(source, stage, buffer, MAX_DEPTH, &has_files);
        free(buffer);
        if (copied && has_files && !rename(stage, target)) {
            strcpy(label, name);
            return IZ_SAVE_BACKUP_DONE;
        }
        if (walk(stage, NULL, NULL, MAX_DEPTH, NULL)) rmdir(stage);
        return copied && !has_files ? IZ_SAVE_BACKUP_EMPTY : IZ_SAVE_BACKUP_ERROR;
    }
    return IZ_SAVE_BACKUP_ERROR;
}

IzSaveBackupResult iz_import_save_slot(const char *source, const char *slot, const char (*users)[33], size_t count) {
    struct stat st;
    if (lstat(source, &st)) return errno == ENOENT ? IZ_SAVE_BACKUP_EMPTY : IZ_SAVE_BACKUP_ERROR;
    if (!count || !S_ISDIR(st.st_mode) || !lstat(slot, &st) || errno != ENOENT) return IZ_SAVE_BACKUP_ERROR;
    char stage[PATH_SIZE];
    const int n = snprintf(stage, sizeof(stage), "%s.import-pending", slot);
    if (n < 0 || n >= (int)sizeof(stage) || mkdir(stage, 0777)) return IZ_SAVE_BACKUP_ERROR;
    unsigned char *buffer = malloc(BUFFER_SIZE);
    bool copied = buffer != NULL, has_files = false;
    for (size_t i = 0; copied && i < count; ++i) {
        char user[PATH_SIZE];
        copied = join(user, stage, users[i]) && !mkdir(user, 0777) &&
                 walk(source, user, buffer, MAX_DEPTH, &has_files);
    }
    free(buffer);
    if (copied && has_files && lstat(slot, &st) && errno == ENOENT && !rename(stage, slot))
        return IZ_SAVE_BACKUP_DONE;
    if (walk(stage, NULL, NULL, MAX_DEPTH, NULL)) rmdir(stage);
    return copied && !has_files ? IZ_SAVE_BACKUP_EMPTY : IZ_SAVE_BACKUP_ERROR;
}

/* Direct-SD saves are mutable during the game. Keep an immutable, verified
 * pre-launch generation beside the slot before exposing it to the process.
 * This is a previous-session recovery point, not an in-game commit journal. */
static bool snapshot_uid(const char *name) {
    if (strlen(name) != 32) return false;
    for (unsigned i = 0; i < 32; ++i)
        if (!((name[i] >= '0' && name[i] <= '9') || (name[i] >= 'a' && name[i] <= 'f') ||
              (name[i] >= 'A' && name[i] <= 'F'))) return false;
    return true;
}

static bool snapshot_attempt(const char *name) {
    if (!name || !*name || strlen(name) > 48) return false;
    for (const char *p = name; *p; ++p)
        if (!((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z') ||
              (*p >= 'A' && *p <= 'Z') || *p == '-' || *p == '_')) return false;
    return true;
}

static FILE *snapshot_open_read(const char *path) {
    struct stat expected, actual;
    if (lstat(path, &expected) || !S_ISREG(expected.st_mode)) return NULL;
    int flags = O_RDONLY;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    const int fd = open(path, flags);
    if (fd < 0) return NULL;
    if (fstat(fd, &actual) || !S_ISREG(actual.st_mode) ||
        expected.st_dev != actual.st_dev || expected.st_ino != actual.st_ino) {
        close(fd);
        return NULL;
    }
    FILE *file = fdopen(fd, "rb");
    if (!file) close(fd);
    return file;
}

static bool snapshot_same_file(const char *source, const char *target,
                               unsigned char *left, unsigned char *right) {
    FILE *a = snapshot_open_read(source), *b = snapshot_open_read(target);
    bool ok = a && b;
    while (ok) {
        const size_t an = fread(left, 1, BUFFER_SIZE, a), bn = fread(right, 1, BUFFER_SIZE, b);
        ok = !ferror(a) && !ferror(b) && an == bn && !memcmp(left, right, an);
        if (!ok || an < BUFFER_SIZE) break;
    }
    if (a && fclose(a)) ok = false;
    if (b && fclose(b)) ok = false;
    return ok;
}

static bool snapshot_copy_file(const char *source, const char *target, unsigned char *buffer) {
    FILE *in = snapshot_open_read(source);
    if (!in) return false;
    int flags = O_WRONLY | O_CREAT | O_EXCL;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    const int fd = open(target, flags, 0666);
    FILE *out = fd >= 0 ? fdopen(fd, "wb") : NULL;
    if (fd >= 0 && !out) close(fd);
    bool ok = out != NULL;
    while (ok) {
        const size_t count = fread(buffer, 1, BUFFER_SIZE, in);
        ok = !ferror(in) && fwrite(buffer, 1, count, out) == count;
        if (!ok || count < BUFFER_SIZE) break;
    }
    if (out) {
        if (ok) ok = !fflush(out) && !fsync(fileno(out));
        if (fclose(out)) ok = false;
    }
    if (fclose(in)) ok = false;
    return ok;
}

#ifndef __SWITCH__
static int count_real_entry(const struct dirent *entry) {
    return strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..");
}
#endif

/* The console's filesystem service reports the count independently of the
 * C directory iterator. A silently shortened listing is not a complete save. */
static bool expected_entry_count(const char *path, uint64_t *count) {
#ifdef __SWITCH__
    FsFileSystem *sd = fsdevGetDeviceFileSystem("sdmc");
    FsDir dir;
    if (!sd || strncmp(path, "sdmc:/", 6) ||
        R_FAILED(fsFsOpenDirectory(sd, path + 5, FsDirOpenMode_ReadDirs | FsDirOpenMode_ReadFiles, &dir)))
        return false;
    s64 total = -1;
    Result rc = fsDirGetEntryCount(&dir, &total);
    fsDirClose(&dir);
    if (R_FAILED(rc) || total < 0) return false;
    *count = (uint64_t)total;
#else
    struct dirent **items = NULL;
    int total = scandir(path, &items, count_real_entry, NULL);
    if (total < 0) return false;
    for (int i = 0; i < total; ++i) free(items[i]);
    free(items);
    *count = (uint64_t)total;
#endif
    return true;
}

static DIR *open_snapshot_directory(const char *path, uint64_t *remaining) {
    return expected_entry_count(path, remaining) ? opendir(path) : NULL;
}

static const struct dirent *next_snapshot_entry(DIR *dir, uint64_t *remaining, bool *ok) {
    for (;;) {
        errno = 0;
        const struct dirent *entry = readdir(dir);
        if (!entry) { *ok = !errno && !*remaining; return NULL; }
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        if (!*remaining) { *ok = false; return NULL; }
        --*remaining;
        return entry;
    }
}

/* Verify both directions so additions/removals between copy and verification
 * cannot silently produce a published partial tree. No symbolic links or
 * special files are accepted anywhere inside an account tree. */
static bool snapshot_tree(const char *source, const char *target, unsigned char *left,
                          unsigned char *right, unsigned depth, bool copy, bool *has_files) {
    struct stat root;
    if (!depth || lstat(source, &root) || !S_ISDIR(root.st_mode)) return false;
    uint64_t remaining;
    DIR *dir = open_snapshot_directory(source, &remaining);
    if (!dir) return false;
    bool ok = true;
    while (ok) {
        const struct dirent *entry = next_snapshot_entry(dir, &remaining, &ok);
        if (!entry) break;
        char from[PATH_SIZE], to[PATH_SIZE];
        struct stat st, other;
        if (!join(from, source, entry->d_name) || !join(to, target, entry->d_name) || lstat(from, &st)) {
            ok = false; break;
        }
        if (S_ISDIR(st.st_mode)) {
            ok = depth > 1 && (copy ? !mkdir(to, 0777) : !lstat(to, &other) && S_ISDIR(other.st_mode)) &&
                 snapshot_tree(from, to, left, right, depth - 1, copy, has_files);
        } else if (S_ISREG(st.st_mode)) {
            ok = copy ? snapshot_copy_file(from, to, left) : snapshot_same_file(from, to, left, right);
            if (ok) *has_files = true;
        } else ok = false;
    }
    if (closedir(dir)) ok = false;
    if (!ok || copy) return ok;
    if (lstat(target, &root) || !S_ISDIR(root.st_mode)) return false;
    dir = open_snapshot_directory(target, &remaining);
    if (!dir) return false;
    while (ok) {
        const struct dirent *entry = next_snapshot_entry(dir, &remaining, &ok);
        if (!entry) break;
        char from[PATH_SIZE], to[PATH_SIZE];
        struct stat st, other;
        ok = join(from, source, entry->d_name) && join(to, target, entry->d_name) &&
             !lstat(from, &st) && !lstat(to, &other) &&
             ((S_ISREG(st.st_mode) && S_ISREG(other.st_mode)) || (S_ISDIR(st.st_mode) && S_ISDIR(other.st_mode)));
    }
    if (closedir(dir)) ok = false;
    return ok;
}

static bool snapshot_accounts(const char *slot, const char *stage, unsigned char *left,
                              unsigned char *right, bool copy, bool *has_files) {
    uint64_t remaining;
    DIR *dir = open_snapshot_directory(slot, &remaining);
    if (!dir) return false;
    bool ok = true;
    while (ok) {
        const struct dirent *entry = next_snapshot_entry(dir, &remaining, &ok);
        if (!entry) break;
        if (!snapshot_uid(entry->d_name)) continue; // diagnostics and unrelated slot metadata
        char from[PATH_SIZE], to[PATH_SIZE];
        struct stat st, other;
        ok = join(from, slot, entry->d_name) && join(to, stage, entry->d_name) &&
             !lstat(from, &st) && S_ISDIR(st.st_mode) &&
             (copy ? !mkdir(to, 0777) : !lstat(to, &other) && S_ISDIR(other.st_mode)) &&
             snapshot_tree(from, to, left, right, MAX_DEPTH, copy, has_files);
    }
    if (closedir(dir)) ok = false;
    if (!ok || copy) return ok;
    // Every copied UID must still exist in the source; non-UID source files
    // are intentionally ignored, but cannot appear in our fresh snapshot.
    dir = open_snapshot_directory(stage, &remaining);
    if (!dir) return false;
    while (ok) {
        const struct dirent *entry = next_snapshot_entry(dir, &remaining, &ok);
        if (!entry) break;
        char from[PATH_SIZE];
        struct stat st;
        ok = snapshot_uid(entry->d_name) && join(from, slot, entry->d_name) &&
             !lstat(from, &st) && S_ISDIR(st.st_mode);
    }
    if (closedir(dir)) ok = false;
    return ok;
}

/* The Switch FS rename service fails if the destination exists. The Linux
 * host checks use the equivalent no-replace operation, including empty dirs. */
static bool publish_new_directory(const char *stage, const char *target) {
#ifdef __SWITCH__
    FsFileSystem *sd = fsdevGetDeviceFileSystem("sdmc");
    return sd && !strncmp(stage, "sdmc:/", 6) && !strncmp(target, "sdmc:/", 6) &&
           R_SUCCEEDED(fsFsRenameDirectory(sd, stage + 5, target + 5));
#elif defined(__linux__)
    return !renameat2(AT_FDCWD, stage, AT_FDCWD, target, RENAME_NOREPLACE);
#elif defined(__APPLE__)
    return !renamex_np(stage, target, RENAME_EXCL);
#else
    (void)stage; (void)target;
    return false;
#endif
}

#include "save_export_inventory.inc"

static IzSaveBackupResult verified_copy(const char *source, const char *stage, const char *target, bool exporting) {
    unsigned char *buffers = malloc(2 * BUFFER_SIZE);
    ExportInventory inventory = {0};
    bool has_files = false, verified_files = false;
    const bool copied = buffers && (!exporting || capture_export_inventory(&inventory, source)) &&
        snapshot_accounts(source, stage, buffers, buffers + BUFFER_SIZE, true, &has_files);
    const bool verified = copied && has_files &&
        snapshot_accounts(source, stage, buffers, buffers + BUFFER_SIZE, false, &verified_files) && verified_files &&
        (!exporting || verify_export(&inventory, source, stage, buffers, buffers + BUFFER_SIZE));
    free_export_inventory(&inventory);
    free(buffers);
    if (verified && publish_new_directory(stage, target)) return IZ_SAVE_BACKUP_DONE;
    struct stat st;
    if (!lstat(stage, &st) && S_ISDIR(st.st_mode) && walk(stage, NULL, NULL, MAX_DEPTH + 1, NULL)) rmdir(stage);
    return copied && !has_files ? IZ_SAVE_BACKUP_EMPTY : IZ_SAVE_BACKUP_ERROR;
}

static IzSaveBackupResult copy_accounts_new(const char *source, const char *root, const char *leaf, bool exporting) {
    char target[PATH_SIZE], stage[PATH_SIZE], pending[96];
    const int n = snprintf(pending, sizeof pending, ".pending-%s", leaf);
    struct stat st;
    if (n <= 0 || (size_t)n >= sizeof pending || !join(target, root, leaf) || !join(stage, root, pending) ||
        lstat(source, &st) || !S_ISDIR(st.st_mode) || lstat(root, &st) || !S_ISDIR(st.st_mode) ||
        !lstat(target, &st) || errno != ENOENT || mkdir(stage, 0777)) return IZ_SAVE_BACKUP_ERROR;
    return verified_copy(source, stage, target, exporting);
}

IzSaveBackupResult iz_copy_save_accounts_new(const char *source, const char *root, const char *leaf) {
    return copy_accounts_new(source, root, leaf, false);
}

IzSaveBackupResult iz_export_save_accounts_new(const char *source, const char *root, const char *leaf) {
    return copy_accounts_new(source, root, leaf, true);
}

#include "save_retention.inc"
#include "save_return_snapshot.inc"

IzSaveBackupResult iz_snapshot_layered_saves(const char *slot, const char *attempt,
                                            char *out_path, size_t capacity) {
    if (out_path && capacity) out_path[0] = 0;
    if (!slot || !*slot || !snapshot_attempt(attempt) || !out_path || !capacity) return IZ_SAVE_BACKUP_ERROR;
    struct stat st;
    if (lstat(slot, &st)) return errno == ENOENT ? IZ_SAVE_BACKUP_EMPTY : IZ_SAVE_BACKUP_ERROR;
    if (!S_ISDIR(st.st_mode)) return IZ_SAVE_BACKUP_ERROR;
    char folder[PATH_SIZE], target[PATH_SIZE], stage[PATH_SIZE];
    const int length = snprintf(folder, sizeof folder, "%s.backups", slot);
    if (length < 0 || length >= (int)sizeof folder) return IZ_SAVE_BACKUP_ERROR;
    if (mkdir(folder, 0777) && (errno != EEXIST || lstat(folder, &st) || !S_ISDIR(st.st_mode)))
        return IZ_SAVE_BACKUP_ERROR;
    for (unsigned counter = 0; counter < 1000; ++counter) {
        char name[64], pending[80];
        snprintf(name, sizeof name, "%s-%03u", attempt, counter);
        snprintf(pending, sizeof pending, ".pending-%s", name);
        if (!join(target, folder, name) || !join(stage, folder, pending) || strlen(target) >= capacity)
            return IZ_SAVE_BACKUP_ERROR;
        // Exclusive pending directories serialize attempts using this name.
        // A final path of any type is a collision and is never removed.
        if (!lstat(target, &st)) continue;
        if (errno != ENOENT) return IZ_SAVE_BACKUP_ERROR;
        char receipt[PATH_SIZE];
        if (!retention_path(receipt, target, auto_name(name) ? ".managed" : ".verified")) return IZ_SAVE_BACKUP_ERROR;
        if (!lstat(receipt, &st)) continue;
        if (errno != ENOENT) return IZ_SAVE_BACKUP_ERROR;
        if (mkdir(stage, 0777)) {
            if (errno == EEXIST) continue;
            return IZ_SAVE_BACKUP_ERROR;
        }
        const IzSaveBackupResult result = verified_copy(slot, stage, target, false);
        if (result == IZ_SAVE_BACKUP_DONE) {
            strcpy(out_path, target);
            retain_after_verification(slot, folder, target, name);
        }
        return result;
    }
    return IZ_SAVE_BACKUP_ERROR;
}

#ifdef IZ_HAS_SWITCH1
#ifndef IZ_BRERUN_TEST_INSTALL
static const char legacy_nro[] = "sdmc:/iz2s/modules/nx-brerun/launcher.nro";
#endif

bool iz_switch1_data_location(const char *self, uint64_t title, char *out, size_t capacity) {
    return iz_title_data_path(self, title, "nsz-", "", false, out, capacity);
}

bool iz_switch1_legacy_location(uint64_t title, char *out, size_t capacity) {
#ifdef IZ_BRERUN_TEST_INSTALL
    (void)title;
    if (capacity) out[0] = 0;
    return false;
#else
    return iz_switch1_data_location(legacy_nro, title, out, capacity);
#endif
}

bool iz_switch1_layered_location(const char *self, uint64_t title, char *out, size_t capacity) {
    return iz_title_data_path(self, title, "nsz-", "-layeredfs", false, out, capacity);
}

bool iz_switch1_save_source(const char *self, uint64_t title, char *out, size_t capacity) {
    if (capacity < sizeof(IZ_SAVE_SUFFIX) ||
        !iz_switch1_data_location(self, title, out, capacity - sizeof(IZ_SAVE_SUFFIX) + 1)) return false;
    strcat(out, IZ_SAVE_SUFFIX);
    struct stat st;
    if (!lstat(out, &st)) return S_ISDIR(st.st_mode);
#ifdef IZ_BRERUN_TEST_INSTALL
    return errno == ENOENT;
#else
    if (errno != ENOENT ||
        !iz_switch1_legacy_location(title, out, capacity - sizeof(IZ_SAVE_SUFFIX) + 1)) return false;
    strcat(out, IZ_SAVE_SUFFIX);
    return true;
#endif
}

bool iz_switch1_data_path(const char *self, uint64_t title, char *out, size_t capacity) {
    if (!iz_app_data_prepare(self) || !iz_switch1_data_location(self, title, out, capacity)) return false;

    struct stat st;
    if (!lstat(out, &st)) return S_ISDIR(st.st_mode);
    if (errno != ENOENT) return false;
#ifdef IZ_BRERUN_TEST_INSTALL
    return true;
#else

    /* Copy old standalone Switch data once. The old installation can still use it. */
    char legacy[PATH_SIZE];
    if (!iz_switch1_legacy_location(title, legacy, sizeof legacy)) return false;
    if (lstat(legacy, &st)) return errno == ENOENT;
    if (!S_ISDIR(st.st_mode)) return false;

    char stage[PATH_SIZE], pending[sizeof(".migrate-nsz-0000000000000000-999")];
    const char *leaf = strrchr(out, '/') + 1;
    for (unsigned i = 0; i < 1000; ++i) {
        snprintf(pending, sizeof(pending), ".migrate-%s-%u", leaf, i);
        const char *slash = strrchr(out, '/');
        if (!slash || snprintf(stage, sizeof stage, "%.*s/%s", (int)(slash - out), out, pending) >= (int)sizeof stage)
            return false;
        if (mkdir(stage, 0777)) {
            if (errno == EEXIST) continue;
            return false;
        }
        unsigned char *buffer = malloc(BUFFER_SIZE);
        bool has_files = false;
        const bool copied = buffer && walk(legacy, stage, buffer, MAX_DEPTH, &has_files);
        free(buffer);
        if (copied && lstat(out, &st) && errno == ENOENT && !rename(stage, out)) return true;
        if (walk(stage, NULL, NULL, MAX_DEPTH, NULL)) rmdir(stage);
        return !lstat(out, &st) && S_ISDIR(st.st_mode);
    }
    return false;
#endif
}
#endif
