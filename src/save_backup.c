#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "save_backup.h"
#include "save_history.h"
#include "sd_rename.h"
#include "sd_entry_count.h"
#include "layered/save_slot.h"
#include "settings.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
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

static bool save_parent_directory(const char *path, char out[PATH_SIZE]) {
    const char *slash = strrchr(path, '/');
    if (!slash) {
        strcpy(out, ".");
        return true;
    }
    const size_t n = slash == path ? 1 : (size_t)(slash - path);
    if (n >= PATH_SIZE) return false;
    memcpy(out, path, n);
    out[n] = 0;
    return true;
}

static bool create_staging_directory(char out[PATH_SIZE], const char *parent, const char *prefix) {
    // The Switch SDK's newlib returns ENOSYS from mkdtemp. mkdir itself
    // reserves the name exclusively, including when a previous run left it in use.
#ifdef __SWITCH__
    const uint64_t ticks = armGetSystemTick();
#else
    const uint64_t ticks = (uint64_t)time(NULL) ^ ((uint64_t)getpid() << 16);
#endif
    const unsigned start = (unsigned)(ticks ^ (ticks >> 24));
    for (unsigned i = 0; i < 128; ++i) {
        char name[48];
        const int n = snprintf(name, sizeof name, "%s%06x", prefix, (start + i) & 0xffffffu);
        if (n <= 0 || n >= (int)sizeof name || !join(out, parent, name)) {
            errno = ENAMETOOLONG;
            return false;
        }
        if (!mkdir(out, 0700)) return true;
        if (errno != EEXIST) return false;
    }
    return false;
}

/* Only caller-owned staging directories or retired duplicate backups reach here. */
static bool remove_save_contents(const char *source, unsigned depth) {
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
        char from[PATH_SIZE];
        struct stat st;
        ok = join(from, source, entry->d_name) && !lstat(from, &st);
        if (ok) ok = S_ISDIR(st.st_mode) ? remove_save_contents(from, depth - 1) && !rmdir(from) : !unlink(from);
    }
    return !closedir(dir) && ok;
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

static bool snapshot_root(const char *tree, const char *name) {
    return snapshot_uid(name) || (!strcmp(name, "device") && iz_device_save_tree(tree));
}

static bool snapshot_attempt(const char *name) {
    if (!name || !*name || strlen(name) > 48) return false;
    for (const char *p = name; *p; ++p)
        if (!((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z') ||
              (*p >= 'A' && *p <= 'Z') || *p == '-' || *p == '_')) return false;
    return true;
}

bool iz_save_snapshot_name(const char *name) {
    if (!name) return false;
    const size_t n = strlen(name);
    if (n < 5 || n >= IZ_HISTORY_NAME || name[n - 4] != '-') return false;
    char attempt[IZ_HISTORY_NAME];
    memcpy(attempt, name, n - 4);
    attempt[n - 4] = 0;
    return snapshot_attempt(attempt) && strspn(name + n - 3, "0123456789") == 3;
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
    struct stat expected, actual;
    bool ok = a && b && !fstat(fileno(a), &expected) && !fstat(fileno(b), &actual) &&
              expected.st_size >= 0 && expected.st_size == actual.st_size;
    uint64_t remaining = ok ? (uint64_t)expected.st_size : 0;
    while (ok) {
        const size_t an = fread(left, 1, BUFFER_SIZE, a), bn = fread(right, 1, BUFFER_SIZE, b);
        ok = !ferror(a) && !ferror(b) && an == bn && an <= remaining && !memcmp(left, right, an);
        if (!ok) break;
        remaining -= an;
        if (an < BUFFER_SIZE) { ok = remaining == 0; break; }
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

static bool expected_entry_count(const char *path, uint64_t *count) {
    return br_sd_entry_count(path, count);
}

DIR *iz_open_save_directory(const char *path, uint64_t *remaining) {
    return expected_entry_count(path, remaining) ? opendir(path) : NULL;
}

const struct dirent *iz_next_save_entry(DIR *dir, uint64_t *remaining, bool *complete) {
    for (;;) {
        errno = 0;
        const struct dirent *entry = readdir(dir);
        if (!entry) { *complete = !errno && !*remaining; return NULL; }
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        if (!*remaining) { *complete = false; return NULL; }
        --*remaining;
        return entry;
    }
}

/* Verify both directions so additions/removals between copy and verification
 * cannot silently produce a published partial tree. No symbolic links or
 * special files are accepted anywhere inside an account tree. */
static bool snapshot_tree(const char *source, const char *target, unsigned char *left,
                          unsigned char *right, unsigned depth, bool copy, bool *has_files);
static bool snapshot_pass(const char *source,const char *target,unsigned char *left,unsigned char *right,
                          unsigned depth,bool copy,bool *has_files,bool union_root) {
    struct stat root;
    if (!depth || lstat(source, &root) || !S_ISDIR(root.st_mode)) return false;
    uint64_t remaining;
    DIR *dir = iz_open_save_directory(source, &remaining);
    if (!dir) return false;
    bool ok = true;
    while (ok) {
        const struct dirent *entry = iz_next_save_entry(dir, &remaining, &ok);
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
    if (!ok || copy || union_root) return ok;
    if (lstat(target, &root) || !S_ISDIR(root.st_mode)) return false;
    dir = iz_open_save_directory(target, &remaining);
    if (!dir) return false;
    while (ok) {
        const struct dirent *entry = iz_next_save_entry(dir, &remaining, &ok);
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

static bool snapshot_tree(const char *source,const char *target,unsigned char *left,unsigned char *right,
                          unsigned depth,bool copy,bool *has_files) {
    return snapshot_pass(source,target,left,right,depth,copy,has_files,false);
}

static bool snapshot_accounts_for_layout(const char *layout, const char *slot, const char *stage, unsigned char *left,
                              unsigned char *right, bool copy, bool *has_files, const char *allowed_metadata) {
    uint64_t remaining;
    DIR *dir = iz_open_save_directory(slot, &remaining);
    if (!dir) return false;
    bool ok = true;
    while (ok) {
        const struct dirent *entry = iz_next_save_entry(dir, &remaining, &ok);
        if (!entry) break;
        if (!snapshot_root(layout, entry->d_name)) continue; // diagnostics and unrelated slot metadata
        char from[PATH_SIZE], to[PATH_SIZE];
        struct stat st, other;
        ok = join(from, slot, entry->d_name) && join(to, stage, entry->d_name) &&
             !lstat(from, &st) && S_ISDIR(st.st_mode) &&
             (copy ? !mkdir(to, 0777) : !lstat(to, &other) && S_ISDIR(other.st_mode)) &&
             snapshot_tree(from, to, left, right, MAX_DEPTH, copy, has_files);
    }
    if (closedir(dir)) ok = false;
    if (!ok || copy) return ok;
    // Validate copied roots against the source layout even for PC exports.
    dir = iz_open_save_directory(stage, &remaining);
    if (!dir) return false;
    while (ok) {
        const struct dirent *entry = iz_next_save_entry(dir, &remaining, &ok);
        if (!entry) break;
        if (allowed_metadata && !strcmp(entry->d_name, allowed_metadata)) continue;
        char from[PATH_SIZE];
        struct stat st;
        ok = snapshot_root(layout, entry->d_name) && join(from, slot, entry->d_name) &&
             !lstat(from, &st) && S_ISDIR(st.st_mode);
    }
    if (closedir(dir)) ok = false;
    return ok;
}

static bool snapshot_accounts(const char *slot, const char *stage, unsigned char *left,
                              unsigned char *right, bool copy, bool *has_files, const char *allowed_metadata) {
    return snapshot_accounts_for_layout(slot, slot, stage, left, right, copy, has_files, allowed_metadata);
}

static bool publish_new_directory(const char *stage, const char *target) {
    return iz_sd_rename_no_replace(stage, target, true);
}

static bool sync_save_directory(const char *path) {
#ifdef __SWITCH__
    (void)path;
    if (R_SUCCEEDED(fsdevCommitDevice("sdmc"))) return true;
    errno = EIO;
    return false;
#else
    int fd = open(path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
    if (fd < 0) return false;
    int result = fsync(fd), error = errno;
    if (close(fd) && !result) return false;
    if (result) errno = error;
    return !result;
#endif
}

#include "save_export_inventory.inc"

static IzSaveBackupResult copy_and_verify_accounts(const char *source, const char *stage, bool exporting) {
    unsigned char *buffers = malloc(2 * BUFFER_SIZE);
    ExportInventory inventory = {0};
    bool has_files = false, verified_files = false;
    const bool copied = buffers && (!exporting || capture_export_inventory(&inventory, source, source)) &&
        snapshot_accounts(source, stage, buffers, buffers + BUFFER_SIZE, true, &has_files, NULL);
    const bool verified = copied && has_files &&
        snapshot_accounts(source, stage, buffers, buffers + BUFFER_SIZE, false, &verified_files, NULL) && verified_files &&
        (!exporting || verify_export(&inventory, source, stage, buffers, buffers + BUFFER_SIZE));
    free_export_inventory(&inventory);
    free(buffers);
    if (verified) return IZ_SAVE_BACKUP_DONE;
    return copied && !has_files ? IZ_SAVE_BACKUP_EMPTY : IZ_SAVE_BACKUP_ERROR;
}

static bool clear_save_stage(const char *stage) {
    struct stat st;
    if (lstat(stage, &st)) return errno == ENOENT;
    return S_ISDIR(st.st_mode) && remove_save_contents(stage, MAX_DEPTH + 1) && !rmdir(stage);
}

static bool new_save_destination(const char *source, const char *root, const char *leaf, char target[PATH_SIZE], bool layered) {
    struct stat st;
    return (layered ? iz_game_slot_path(root, iz_layered_slot_number(leaf), target, PATH_SIZE) : join(target, root, leaf)) && !lstat(source, &st) && S_ISDIR(st.st_mode) &&
           !lstat(root, &st) && S_ISDIR(st.st_mode) && lstat(target, &st) && errno == ENOENT;
}

#include "save_retention.inc"
#include "save_return_snapshot.inc"

#define RESTORE_STAGE_PREFIX ".restore-"
#define RESTORE_STAGE_RECEIPT "BreRun-restore.txt"
#define RESTORE_RECEIPT_V1 "BreRun save restore staging v1\nTarget: slot-"
#define RESTORE_RECEIPT_V2 "BreRun save restore staging v2\nTarget: slot-"
#define RESTORE_READY "ready"
#define RESTORE_PUBLICATION ".brerun-restore-publication"
#define RESTORE_PUBLICATION_HEADER "BreRun restore publication v1"

static bool numbered_stage_name(const char *name, const char *prefix) {
    const size_t length = strlen(prefix);
    return !strncmp(name, prefix, length) && strlen(name + length) == 6 &&
           strspn(name + length, "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz") == 6;
}

static bool write_restore_receipt(const char *path, const char *leaf) {
    FILE *f = fopen(path, "wx");
    if (!f) return false;
    bool ok = fprintf(f, "BreRun save restore staging v2\nTarget: %s\n", leaf) > 0 &&
        !fflush(f) && !fsync(fileno(f));
    if (fclose(f)) ok = false;
    if (!ok) unlink(path);
    return ok;
}

/* -1 is an I/O failure, zero means this is not a recognized receipt. */
static int read_restore_receipt(const char *attempt, unsigned *slot) {
    char path[PATH_SIZE], raw[sizeof RESTORE_RECEIPT_V2 + 2];
    struct stat st;
    if (lstat(attempt, &st) || !join(path, attempt, RESTORE_STAGE_RECEIPT)) return -1;
    if (!S_ISDIR(st.st_mode)) return 0;
    FILE *f = snapshot_open_read(path);
    if (!f) {
        if (lstat(path, &st)) return errno == ENOENT ? 0 : -1;
        return S_ISREG(st.st_mode) ? -1 : 0;
    }
    const size_t count = fread(raw, 1, sizeof raw, f), prefix = sizeof RESTORE_RECEIPT_V2 - 1;
    const bool failed = ferror(f) || (count < sizeof raw && !feof(f));
    if (fclose(f) || failed) return -1;
    if (count != prefix + 2 || raw[prefix] < '1' || raw[prefix] > '9' || raw[prefix + 1] != '\n') return 0;
    unsigned version = 0;
    if (!memcmp(raw, RESTORE_RECEIPT_V2, prefix)) version = 2;
    else if (!memcmp(raw, RESTORE_RECEIPT_V1, prefix)) version = 1;
    if (version) *slot = raw[prefix] - '0';
    return version;
}

typedef struct {
    const char *file, *header;
} SavePublicationFormat;

static const SavePublicationFormat restore_publication = {RESTORE_PUBLICATION, RESTORE_PUBLICATION_HEADER};
static const SavePublicationFormat import_publication = {".brerun-import-publication", "BreRun import publication v1"};

typedef struct {
    char name[48], digest[65];
} SavePublication;

static bool write_save_publication(const SavePublicationFormat *format, const char *tree, const char *source,
                                   const char *target, const char *attempt, const char *digest) {
    char path[PATH_SIZE];
    if (strpbrk(source, "\r\n") || strpbrk(target, "\r\n") || !join(path, tree, format->file)) return false;
    const char *name = strrchr(attempt, '/') + 1;
    FILE *f = fopen(path, "wx");
    if (!f) return false;
    bool ok = fprintf(f, "%s\n%s\n%s\n%s\n%s\n", format->header, name, source, target, digest) > 0 &&
              !fflush(f) && !fsync(fileno(f));
    if (fclose(f)) ok = false;
    return ok;
}

static bool save_receipt_line(FILE *f, char *line, size_t capacity) {
    if (!fgets(line, capacity, f)) return false;
    const size_t size = strlen(line);
    if (!size || line[size - 1] != '\n') return false;
    line[size - 1] = 0;
    return true;
}

static bool read_save_publication(const SavePublicationFormat *format, const char *prefix, const char *tree,
                                  const char *source, const char *target, SavePublication *proof) {
    char path[PATH_SIZE], line[PATH_SIZE + 1];
    if (!return_directory(tree) || !join(path, tree, format->file)) return false;
    FILE *f = snapshot_open_read(path);
    if (!f) return false;
    bool ok = save_receipt_line(f, line, sizeof line) && !strcmp(line, format->header) &&
              save_receipt_line(f, line, sizeof line) && strlen(line) < sizeof proof->name &&
              numbered_stage_name(line, prefix);
    if (ok) {
        strcpy(proof->name, line);
        ok = save_receipt_line(f, line, sizeof line) && !strcmp(line, source) &&
             save_receipt_line(f, line, sizeof line) && !strcmp(line, target) &&
             save_receipt_line(f, line, sizeof line) && strlen(line) == 64 &&
             strspn(line, "0123456789abcdef") == 64 && fgetc(f) == EOF && !ferror(f);
        if (ok) strcpy(proof->digest, line);
    }
    return !fclose(f) && ok;
}

// Deletion removes the entire directory, including files excluded by the
// account-only export filter. Bind confirmation to everything it will remove.
bool iz_save_deletion_digest(const char *tree, char digest[65], const atomic_bool *cancel) {
    ExportInventory inventory = {0};
    unsigned char *buffer = malloc(BUFFER_SIZE);
    bool ok = buffer && return_directory(tree) && capture_export_inventory(&inventory, tree, NULL) &&
              inventory_digest_checked(tree, &inventory, buffer, digest, cancel);
    free_export_inventory(&inventory);
    free(buffer);
    return ok;
}

static bool save_tree_digest(const char *tree, char digest[65], unsigned proof_entries) {
    ExportInventory inventory = {0};
    unsigned char *buffer = malloc(BUFFER_SIZE);
    const bool ok = buffer && return_directory(tree) && return_digest(tree, &inventory, buffer, digest) &&
        (!proof_entries || exact_save_root(tree, &inventory, proof_entries));
    free_export_inventory(&inventory);
    free(buffer);
    return ok;
}

typedef enum { RESTORE_IO_ERROR, RESTORE_UNRECOGNIZED, RESTORE_INCOMPLETE, RESTORE_PREPARED } RestoreStage;

static RestoreStage restore_stage(const char *attempt, unsigned version, char ready[PATH_SIZE]) {
    char tmp[PATH_SIZE];
    struct stat st;
    uint64_t count;
    if (!expected_entry_count(attempt, &count)) return RESTORE_IO_ERROR;
    if (count == 1) return RESTORE_INCOMPLETE;
    if (count != 2 || !join(tmp, attempt, "tmp")) return RESTORE_UNRECOGNIZED;
    if (!lstat(tmp, &st)) return S_ISDIR(st.st_mode) ? RESTORE_INCOMPLETE : RESTORE_UNRECOGNIZED;
    if (errno != ENOENT) return RESTORE_IO_ERROR;
    if (version != 2 || !join(ready, attempt, RESTORE_READY)) return RESTORE_UNRECOGNIZED;
    if (lstat(ready, &st)) return errno == ENOENT ? RESTORE_UNRECOGNIZED : RESTORE_IO_ERROR;
    return S_ISDIR(st.st_mode) ? RESTORE_PREPARED : RESTORE_UNRECOGNIZED;
}

bool iz_save_slot_committed(const char *slot) {
    return !snapshot_marker_may_exist(slot, import_publication.file) &&
           !snapshot_marker_may_exist(slot, restore_publication.file);
}

/* Never treat a shortened directory listing as permission to delete a slot. */
bool iz_save_restore_scan(const char *root, unsigned slot, IzSaveRestoreWork *out) {
    uint64_t remaining;
    *out = (IzSaveRestoreWork){0};
    DIR *dir = iz_open_save_directory(root, &remaining);
    if (!dir) return false;
    bool complete = true;
    while (complete) {
        const struct dirent *entry = iz_next_save_entry(dir, &remaining, &complete);
        if (!entry) break;
        const char *name = entry->d_name;
        char attempt[PATH_SIZE], ready[PATH_SIZE];
        unsigned destination = 0;
        if (!numbered_stage_name(name, RESTORE_STAGE_PREFIX)) continue;
        if (!join(attempt, root, name)) { complete = false; break; }
        const int version = read_restore_receipt(attempt, &destination);
        if (version < 0) { complete = false; break; }
        if (!version || (out->slot && destination != slot)) continue;
        const RestoreStage state = restore_stage(attempt, version, ready);
        if (state == RESTORE_IO_ERROR) { complete = false; break; }
        if (state == RESTORE_UNRECOGNIZED) continue;
        if (out->slot == slot && state != RESTORE_PREPARED) continue;
        strcpy(out->name, name);
        out->slot = destination;
    }
    if (closedir(dir) || !complete) {
        *out = (IzSaveRestoreWork){0};
        return false;
    }
    return true;
}

#ifndef __SWITCH__
static bool sync_save_tree(const char *path, unsigned depth) {
    if (!depth) return false;
    uint64_t remaining;
    DIR *dir = iz_open_save_directory(path, &remaining);
    if (!dir) return false;
    bool ok = true;
    while (ok) {
        const struct dirent *entry = iz_next_save_entry(dir, &remaining, &ok);
        if (!entry) break;
        char child[PATH_SIZE];
        struct stat st;
        ok = join(child, path, entry->d_name) && !lstat(child, &st) &&
             (S_ISDIR(st.st_mode) ? sync_save_tree(child, depth - 1) : S_ISREG(st.st_mode));
    }
    if (closedir(dir)) ok = false;
    return ok && sync_save_directory(path);
}
#endif

static bool sync_prepared_save(const char *tree, const char *parent) {
#ifdef __SWITCH__
    (void)tree;
#else
    // Files were flushed while copying. Commit directory entries child first.
    if (!sync_save_tree(tree, MAX_DEPTH + 1)) return false;
#endif
    return sync_save_directory(parent);
}

static bool verify_imported_profiles(const char *source, const char *tree, const char (*users)[33],
                                     size_t count, unsigned metadata, unsigned char *buffers, bool *has_files) {
    uint64_t profiles;
    if (!expected_entry_count(tree, &profiles) || profiles != count + metadata) return false;
    for (size_t i = 0; i < count; ++i) {
        char user[PATH_SIZE];
        if (!join(user, tree, users[i]) || !return_directory(user) ||
            !snapshot_tree(source, user, buffers, buffers + BUFFER_SIZE, MAX_DEPTH, false, has_files)) return false;
    }
    return true;
}

static IzSaveBackupResult copy_direct_save(const char *source, const char *stage, const char (*users)[33], size_t count) {
    unsigned char *buffers = malloc(2 * BUFFER_SIZE);
    if (!buffers) return IZ_SAVE_BACKUP_ERROR;
    bool ok = true, copied_files = false, verified_files = false;
    for (size_t i = 0; ok && i < count; ++i) {
        char user[PATH_SIZE];
        ok = join(user, stage, users[i]) && !mkdir(user, 0777) &&
             snapshot_tree(source, user, buffers, buffers + BUFFER_SIZE, MAX_DEPTH, true, &copied_files);
    }
    if (ok) ok = verify_imported_profiles(source, stage, users, count, 0, buffers, &verified_files);
    free(buffers);
    if (!ok || copied_files != verified_files) return IZ_SAVE_BACKUP_ERROR;
    return verified_files ? IZ_SAVE_BACKUP_DONE : IZ_SAVE_BACKUP_EMPTY;
}

static bool import_paths(const char *slot, char root[PATH_SIZE], char prefix[32]) {
    if (!slot || !*slot) return false;
    const char *last_slash = strrchr(slot, '/');
    const char *name = last_slash ? last_slash + 1 : slot;
    const int n = *name ? snprintf(prefix, 32, ".import-%s-", name) : -1;
    return n > 0 && n < 32 && save_parent_directory(slot, root) && return_directory(root);
}

static bool valid_import_users(const char (*users)[33], size_t count) {
    if (!users || !count || count > 8) return false;
    for (size_t i = 0; i < count; ++i) {
        if (users[i][32] || !snapshot_uid(users[i])) return false;
        for (size_t j = 0; j < i; ++j)
            if (!strcasecmp(users[i], users[j])) return false;
    }
    return true;
}

static IzSaveBackupResult commit_import_publication(const char *source, const char *slot, const char *root,
                                                    const char *prefix, const char *attempt, const char *digest) {
    if (!sync_save_directory(slot) || !sync_save_directory(root)) return IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED;
    char receipt[PATH_SIZE];
    SavePublication proof;
    if (read_save_publication(&import_publication, prefix, slot, source, slot, &proof) &&
        !strcmp(proof.name, attempt) && !strcmp(proof.digest, digest) &&
        join(receipt, slot, import_publication.file) && !unlink(receipt))
        sync_save_directory(slot); // Only the receipt changed after the slot was committed.
    return IZ_SAVE_BACKUP_DONE;
}

bool iz_import_save_pending(const char *source, const char *slot) {
    char root[PATH_SIZE], prefix[32];
    SavePublication proof;
    return source && *source && import_paths(slot, root, prefix) &&
           read_save_publication(&import_publication, prefix, slot, source, slot, &proof);
}

static bool verify_import_publication(const char *source, const char *tree, const char *slot, const char *prefix,
                                      const char (*users)[33], size_t count, const SavePublication *proof) {
    unsigned char *buffers = malloc(2 * BUFFER_SIZE);
    bool has_files = false;
    const bool verified = buffers && verify_imported_profiles(source, tree, users, count, 1, buffers, &has_files) &&
                          has_files;
    free(buffers);
    char actual[65];
    SavePublication current;
    return verified && save_tree_digest(tree, actual, 1) && !strcmp(proof->digest, actual) &&
        read_save_publication(&import_publication, prefix, tree, source, slot, &current) &&
        !strcmp(proof->name, current.name) && !strcmp(proof->digest, current.digest);
}

IzSaveBackupResult iz_confirm_import_save(const char *source, const char *slot, const char (*users)[33], size_t count) {
    char root[PATH_SIZE], prefix[32];
    SavePublication proof;
    if (!source || !*source || !valid_import_users(users, count) || !import_paths(slot, root, prefix) ||
        !read_save_publication(&import_publication, prefix, slot, source, slot, &proof) ||
        !verify_import_publication(source, slot, slot, prefix, users, count, &proof)) return IZ_SAVE_BACKUP_ERROR;
    return commit_import_publication(source, slot, root, prefix, proof.name, proof.digest);
}

typedef enum { SAVE_LOOKUP_ERROR, SAVE_LOOKUP_EMPTY, SAVE_LOOKUP_READY } SaveLookup;

static SaveLookup find_prepared_import(const char *source, const char *slot, const char *root, const char *prefix,
                                 const char (*users)[33], size_t count, char stage[PATH_SIZE], SavePublication *proof) {
    uint64_t remaining;
    DIR *dir = iz_open_save_directory(root, &remaining);
    if (!dir) return SAVE_LOOKUP_ERROR;
    bool complete = true, found = false;
    while (complete) {
        const struct dirent *entry = iz_next_save_entry(dir, &remaining, &complete);
        if (!entry) break;
        if (found) continue;  // Finish counting without verifying the same payload again.
        const char *name = entry->d_name;
        if (!numbered_stage_name(name, prefix) || !join(stage, root, name) ||
            !read_save_publication(&import_publication, prefix, stage, source, slot, proof) ||
            strcmp(proof->name, name) || !verify_import_publication(source, stage, slot, prefix, users, count, proof))
            continue;
        found = true;
    }
    if (closedir(dir) || !complete) return SAVE_LOOKUP_ERROR;
    return found ? SAVE_LOOKUP_READY : SAVE_LOOKUP_EMPTY;
}

static bool seal_import(const char *stage, const char *source, const char *slot, const char *digest) {
    const SavePublicationFormat sealing = {".brerun-import-sealing", import_publication.header};
    char partial[PATH_SIZE], receipt[PATH_SIZE];
    // Expose the receipt only after the writer has finished flushing it.
    // An import with a published receipt must not be modified by its creator.
    return join(partial, stage, sealing.file) && join(receipt, stage, import_publication.file) &&
        write_save_publication(&sealing, stage, source, slot, stage, digest) &&
        iz_sd_rename_no_replace(partial, receipt, false);
}

static IzSaveBackupResult publish_prepared_import(const char *source, const char *slot, const char *root,
                                                  const char *prefix, const char *stage, const char *digest) {
    const char *name = strrchr(stage, '/') + 1;
    SavePublication current;
    if (!sync_prepared_save(stage, root) ||
        !read_save_publication(&import_publication, prefix, stage, source, slot, &current) ||
        strcmp(current.name, name) || strcmp(current.digest, digest) ||
        !publish_new_directory(stage, slot)) return IZ_SAVE_BACKUP_ERROR;
    return commit_import_publication(source, slot, root, prefix, name, digest);
}

IzSaveBackupResult iz_import_save_slot(const char *source, const char *slot, const char (*users)[33], size_t count) {
    struct stat st;
    if (!source || !*source || !slot || !*slot || !valid_import_users(users, count)) return IZ_SAVE_BACKUP_ERROR;
    if (lstat(source, &st)) return errno == ENOENT ? IZ_SAVE_BACKUP_EMPTY : IZ_SAVE_BACKUP_ERROR;
    if (!S_ISDIR(st.st_mode) || !lstat(slot, &st) || errno != ENOENT) return IZ_SAVE_BACKUP_ERROR;

    char root[PATH_SIZE], prefix[32], stage[PATH_SIZE], digest[65];
    SavePublication proof;
    if (!import_paths(slot, root, prefix)) return IZ_SAVE_BACKUP_ERROR;
    const SaveLookup lookup = find_prepared_import(source, slot, root, prefix, users, count, stage, &proof);
    if (lookup == SAVE_LOOKUP_ERROR) return IZ_SAVE_BACKUP_ERROR;
    if (lookup == SAVE_LOOKUP_READY) {
#ifndef __SWITCH__
        // A v161 writer could leave a readable receipt before its file flush.
        // Re-flush it before relying on the directory entry on a POSIX host.
        char receipt[PATH_SIZE];
        FILE *file = join(receipt, stage, import_publication.file) ? snapshot_open_read(receipt) : NULL;
        if (!file) return IZ_SAVE_BACKUP_ERROR;
        const bool synced = !fsync(fileno(file));
        if (fclose(file) || !synced) return IZ_SAVE_BACKUP_ERROR;
#endif
        return publish_prepared_import(source, slot, root, prefix, stage, proof.digest);
    }
    if (!lstat(slot, &st) || errno != ENOENT || !create_staging_directory(stage, root, prefix))
        return IZ_SAVE_BACKUP_ERROR;
    // Unverified attempts stay in place. A fresh copy uses its own directory.
    const IzSaveBackupResult copied = copy_direct_save(source, stage, users, count);
    if (copied == IZ_SAVE_BACKUP_DONE && save_tree_digest(stage, digest, 0) && seal_import(stage, source, slot, digest))
        return publish_prepared_import(source, slot, root, prefix, stage, digest);
    char receipt[PATH_SIZE];
    if (!join(receipt, stage, import_publication.file) || (lstat(receipt, &st) && errno == ENOENT))
        clear_save_stage(stage);
    return copied == IZ_SAVE_BACKUP_EMPTY ? copied : IZ_SAVE_BACKUP_ERROR;
}

static bool sync_restore_parents(const char *attempt, const char *root) {
#ifdef __SWITCH__
    (void)attempt;
    return sync_save_directory(root); // The commit covers the entire card.
#else
    const bool stage_parent = sync_save_directory(attempt);
    return sync_save_directory(root) && stage_parent;
#endif
}

static IzSaveBackupResult publish_prepared_restore(const char *ready, const char *target, const char *attempt,
                                                    const char *root) {
    if (!sync_save_directory(ready) || !sync_save_directory(attempt) || !publish_new_directory(ready, target))
        return IZ_SAVE_BACKUP_ERROR;
    return sync_restore_parents(attempt, root) ? IZ_SAVE_BACKUP_DONE : IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED;
}

static IzSaveBackupResult restore_accounts(const char *source, const char *stage, const char *ready,
                                           const char *target, const char *attempt, const char *root,
                                           const char *digest, bool *prepared) {
    const IzSaveBackupResult result = copy_and_verify_accounts(source, stage, false);
    if ((result == IZ_SAVE_BACKUP_DONE || result == IZ_SAVE_BACKUP_EMPTY) &&
        !restored_snapshot_matches_seal(stage, digest)) return IZ_SAVE_BACKUP_INVALID_SNAPSHOT;
    if (result != IZ_SAVE_BACKUP_DONE) return result;
    char published_digest[65];
    if (*digest) strcpy(published_digest, digest);
    else if (!save_tree_digest(stage, published_digest, 0)) return IZ_SAVE_BACKUP_ERROR;
    // The proof travels with the directory. A losing no-replace rename
    // cannot leave proof in the slot that won, even if its files are identical.
    if (!write_save_publication(&restore_publication, stage, source, target, attempt, published_digest)) return IZ_SAVE_BACKUP_ERROR;
    // A ready tree is immutable. No copying process has open output files
    // once the no-replace rename makes it visible to another attempt.
    if (!sync_prepared_save(stage, attempt) || !publish_new_directory(stage, ready)) return IZ_SAVE_BACKUP_ERROR;
    *prepared = true;
    return publish_prepared_restore(ready, target, attempt, root);
}

static void finish_restore_stage(const char *attempt, const char *ready, const char *marker) {
    struct stat st;
    uint64_t count;
    if (lstat(ready, &st) && errno == ENOENT && expected_entry_count(attempt, &count) && count == 1) {
        if (!unlink(marker)) rmdir(attempt);
    }
}

static void finish_restore_publication(const char *source, const char *target, const char *attempt,
                                      const char *ready, const char *marker, const char *root) {
    char path[PATH_SIZE];
    SavePublication proof;
    if (read_save_publication(&restore_publication, RESTORE_STAGE_PREFIX, target, source, target, &proof) &&
        !strcmp(proof.name, strrchr(attempt, '/') + 1) && join(path, target, RESTORE_PUBLICATION) && !unlink(path)) {
        finish_restore_stage(attempt, ready, marker);
        // The slot has already been committed. A failed cleanup flush can
        // bring back the evidence, which is safe to verify again.
        sync_save_directory(target);
        sync_save_directory(root);
    }
}

static bool restore_publication_paths(const char *source, const char *root, unsigned slot, char target[PATH_SIZE],
                                      char attempt[PATH_SIZE], char ready[PATH_SIZE], SavePublication *proof) {
    char leaf[20];
    unsigned recorded = 0;
    uint64_t entries;
    struct stat st;
    if (slot < 1 || slot > 9 || !return_directory(root)) return false;
    snprintf(leaf, sizeof leaf, "slot-%u", slot);
    return iz_game_slot_path(root, slot, target, PATH_SIZE) && read_save_publication(&restore_publication, RESTORE_STAGE_PREFIX, target, source, target, proof) &&
        join(attempt, root, proof->name) && read_restore_receipt(attempt, &recorded) == 2 && recorded == slot &&
        expected_entry_count(attempt, &entries) && entries == 1 && join(ready, attempt, RESTORE_READY) &&
        lstat(ready, &st) && errno == ENOENT;
}

unsigned iz_save_restore_confirmable(const char *source, const char *root) {
    unsigned slots = 0;
    for (unsigned slot = 1; slot <= 9; ++slot) {
        char target[PATH_SIZE], attempt[PATH_SIZE], ready[PATH_SIZE];
        SavePublication proof;
        if (restore_publication_paths(source, root, slot, target, attempt, ready, &proof))
            slots |= 1u << slot;
    }
    return slots;
}

IzSaveBackupResult iz_confirm_save_restore(const char *source, const char *root, unsigned slot) {
    char target[PATH_SIZE], attempt[PATH_SIZE], ready[PATH_SIZE], marker[PATH_SIZE];
    char sealed[65], actual[65];
    SavePublication proof, current;
    if (!restore_publication_paths(source, root, slot, target, attempt, ready, &proof) ||
        !join(marker, attempt, RESTORE_STAGE_RECEIPT) || !read_restore_snapshot_seal(source, sealed) ||
        (*sealed && strcmp(proof.digest, sealed)) ||
        !save_tree_digest(source, actual, 0) || strcmp(proof.digest, actual) ||
        !save_tree_digest(target, actual, 1) || strcmp(proof.digest, actual) ||
        !read_save_publication(&restore_publication, RESTORE_STAGE_PREFIX, target, source, target, &current) || strcmp(current.name, proof.name) ||
        strcmp(current.digest, proof.digest)) return IZ_SAVE_BACKUP_ERROR;

    if (!sync_save_directory(target) || !sync_restore_parents(attempt, root))
        return IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED;
    finish_restore_publication(source, target, attempt, ready, marker, root);
    return IZ_SAVE_BACKUP_DONE;
}

static void report_restore_retry(const char *attempt, const char *ready, const char *target,
                                 char retry_name[IZ_RESTORE_NAME_SIZE]) {
    struct stat st;
    const char *leaf = strrchr(attempt, '/');
    if (retry_name && leaf && strlen(leaf + 1) < IZ_RESTORE_NAME_SIZE &&
        lstat(target, &st) && errno == ENOENT && !lstat(ready, &st) && S_ISDIR(st.st_mode))
        snprintf(retry_name, IZ_RESTORE_NAME_SIZE, "%s", leaf + 1);
}

static bool seal_legacy_restore(const char *source, const char *ready, const char *proof_path,
                                const char *target, const char *attempt, const char *root, const char *sealed) {
    char scratch[PATH_SIZE], file[PATH_SIZE], digest[65];
    if (!*sealed && !save_tree_digest(ready, digest, 0)) return false;
    // A cut while writing the receipt leaves the old ready tree usable.
    if (!create_staging_directory(scratch, root, ".restore-proof-")) return false;
    const bool sealed_ready = join(file, scratch, RESTORE_PUBLICATION) &&
        write_save_publication(&restore_publication, scratch, source, target, attempt, *sealed ? sealed : digest) &&
        iz_sd_rename_no_replace(file, proof_path, false);
    clear_save_stage(scratch);
    return sealed_ready;
}

static bool resume_restore(const char *source, const char *root, const char *leaf, const char *target,
                           const char *digest, IzSaveBackupResult *result, char retry_name[IZ_RESTORE_NAME_SIZE]) {
    const unsigned destination = iz_layered_slot_number(leaf);
    if (!destination) return false;
    uint64_t remaining;
    DIR *dir = iz_open_save_directory(root, &remaining);
    // Only a complete negative search permits creating a new copy.
    if (!dir) { *result = IZ_SAVE_BACKUP_ERROR; return true; }
    bool complete = true, found = false, marked = false;
    char attempt[PATH_SIZE], ready[PATH_SIZE], marker[PATH_SIZE], proof_path[PATH_SIZE];
    while (complete) {
        const struct dirent *entry = iz_next_save_entry(dir, &remaining, &complete);
        if (!entry) break;
        if (found || !numbered_stage_name(entry->d_name, RESTORE_STAGE_PREFIX)) continue;
        if (!join(attempt, root, entry->d_name)) { complete = false; break; }
        unsigned slot = 0;
        const int version = read_restore_receipt(attempt, &slot);
        if (version < 0) { complete = false; break; }
        if (version != 2 || slot != destination) continue;
        const RestoreStage state = restore_stage(attempt, version, ready);
        if (state == RESTORE_IO_ERROR) { complete = false; break; }
        if (state != RESTORE_PREPARED) continue;
        if (!join(marker, attempt, RESTORE_STAGE_RECEIPT) || !join(proof_path, ready, RESTORE_PUBLICATION)) {
            complete = false;
            break;
        }
        char actual[65];
        struct stat st;
        SavePublication proof;
        marked = !lstat(proof_path, &st);
        if (marked) {
            if (!read_save_publication(&restore_publication, RESTORE_STAGE_PREFIX, ready, source, target, &proof) || strcmp(proof.name, entry->d_name) ||
                !save_tree_digest(source, actual, 0)) continue;
            if (*digest && strcmp(digest, actual)) {
                *result = IZ_SAVE_BACKUP_INVALID_SNAPSHOT;
                continue;
            }
            if (strcmp(proof.digest, actual) ||
                !save_tree_digest(ready, actual, 1) || strcmp(proof.digest, actual)) continue;
        } else {
            if (errno != ENOENT) { complete = false; break; }
            unsigned char *buffers = malloc(2 * BUFFER_SIZE);
            bool has_files = false;
            const bool matches = buffers &&
                snapshot_accounts(source, ready, buffers, buffers + BUFFER_SIZE, false, &has_files, NULL) && has_files;
            free(buffers);
            if (!matches) continue;
        }
        if (marked ? (*digest && strcmp(proof.digest, digest)) : !restored_snapshot_matches_seal(ready, digest)) {
            *result = IZ_SAVE_BACKUP_INVALID_SNAPSHOT;
            continue;
        }
        found = true;
    }
    if (closedir(dir) || !complete) {
        *result = IZ_SAVE_BACKUP_ERROR;
        return true;
    }
    if (!found) return *result == IZ_SAVE_BACKUP_INVALID_SNAPSHOT;
    // Publishing moves the ready tree. Do not do it while enumerating its parent.
    *result = marked || seal_legacy_restore(source, ready, proof_path, target, attempt, root, digest) ?
        publish_prepared_restore(ready, target, attempt, root) : IZ_SAVE_BACKUP_ERROR;
    if (*result == IZ_SAVE_BACKUP_ERROR) report_restore_retry(attempt, ready, target, retry_name);
    else if (*result == IZ_SAVE_BACKUP_DONE)
        finish_restore_publication(source, target, attempt, ready, marker, root);
    return true;
}

IzSaveBackupResult iz_copy_save_accounts_new(const char *source, const char *root, const char *leaf, bool allow_copy,
                                            char retry_name[IZ_RESTORE_NAME_SIZE]) {
    char target[PATH_SIZE], attempt[PATH_SIZE], stage[PATH_SIZE], ready[PATH_SIZE], marker[PATH_SIZE];
    if (retry_name) retry_name[0] = 0;
    if (allow_copy && !iz_game_layout_prepare(root)) return IZ_SAVE_BACKUP_ERROR;
    if (!new_save_destination(source, root, leaf, target, true)) return IZ_SAVE_BACKUP_ERROR;
    char digest[65];
    if (!read_restore_snapshot_seal(source, digest)) return IZ_SAVE_BACKUP_INVALID_SNAPSHOT;
    IzSaveBackupResult result = IZ_SAVE_BACKUP_ERROR;
    if (resume_restore(source, root, leaf, target, digest, &result, retry_name) || !allow_copy) return result;
    if (!new_save_destination(source, root, leaf, target, true) ||
        !create_staging_directory(attempt, root, RESTORE_STAGE_PREFIX)) return IZ_SAVE_BACKUP_ERROR;
    // The receipt stays outside the account tree. A retry owns a fresh path,
    // and publication never replaces a slot another attempt already created.
    bool named = join(marker, attempt, RESTORE_STAGE_RECEIPT) && write_restore_receipt(marker, leaf);
    if (named && join(ready, attempt, RESTORE_READY)) {
        bool prepared = false;
        if (sync_restore_parents(attempt, root) && join(stage, attempt, "tmp") && !mkdir(stage, 0777)) {
            result = restore_accounts(source, stage, ready, target, attempt, root, digest, &prepared);
            if (!prepared && !clear_save_stage(stage)) return result;
        }
        // After the ready rename only the successful publisher removes the
        // receipt. A competing attempt may have taken responsibility by now.
        if (prepared && result == IZ_SAVE_BACKUP_ERROR) report_restore_retry(attempt, ready, target, retry_name);
        else if (result == IZ_SAVE_BACKUP_DONE) finish_restore_publication(source, target, attempt, ready, marker, root);
        else if (result != IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED) finish_restore_stage(attempt, ready, marker);
    } else {
        if (named) unlink(marker);
        rmdir(attempt);
    }
    return result;
}

static bool export_paths(const char *root, const char *leaf, char stage[PATH_SIZE], char target[PATH_SIZE]) {
    char pending[96];
    const int n = snprintf(pending, sizeof pending, ".pending-%s", leaf);
    return n > 0 && (size_t)n < sizeof pending && join(stage, root, pending) && join(target, root, leaf);
}

#include "save_direct_batch.inc"
#include "save_folder.inc"

static IzSaveBackupResult export_accounts(const char *source, const char *root, const char *leaf, uint64_t title) {
    char target[PATH_SIZE], stage[PATH_SIZE];
    if (!export_paths(root, leaf, stage, target) || !new_save_destination(source, root, leaf, target, false) ||
        mkdir(stage, 0777)) return IZ_SAVE_BACKUP_ERROR;
    const IzSaveBackupResult copied = copy_and_verify_accounts(source, stage, true);
    if (copied == IZ_SAVE_BACKUP_DONE && (!title || write_folder_receipt(stage, source, title, leaf)) &&
        sync_prepared_save(stage, root) && publish_new_directory(stage, target))
        return sync_save_directory(root) ? IZ_SAVE_BACKUP_DONE : IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED;
    clear_save_stage(stage);
    return copied == IZ_SAVE_BACKUP_EMPTY ? copied : IZ_SAVE_BACKUP_ERROR;
}

IzSaveBackupResult iz_export_save_accounts_new(const char *source, const char *root, const char *leaf) {
    return export_accounts(source, root, leaf, 0);
}

static bool ensure_save_folder(const char *path) {
    return !mkdir(path, 0777) || (errno == EEXIST && return_directory(path));
}

static IzSaveBackupResult backup_direct_slot(const char *self,uint64_t title,unsigned number,
                                             const char *digest,char label[IZ_SAVE_BACKUP_LABEL_SIZE]) {
    char source[PATH_SIZE], data[PATH_SIZE], backups[PATH_SIZE], direct[PATH_SIZE], folder[PATH_SIZE];
    struct stat st;
    label[0] = 0;
    if (!iz_game_data_path(self,title,data,sizeof data) || !iz_direct_slots_ready(data) ||
        !iz_direct_slot_path(data,number,source,sizeof source)) return IZ_SAVE_BACKUP_ERROR;
    if (lstat(source, &st)) return errno == ENOENT ? IZ_SAVE_BACKUP_EMPTY : IZ_SAVE_BACKUP_ERROR;
    const char *slot = strrchr(source, '/');
    if (!slot || !iz_game_slot_number(slot + 1)) return IZ_SAVE_BACKUP_ERROR;
    ++slot;
    if (!S_ISDIR(st.st_mode) ||
        !iz_game_layout_prepare(data) ||
        !join(backups, data, "backups") || !join(direct, backups, "direct") || !join(folder, direct, slot) ||
        !ensure_save_folder(direct) || !ensure_save_folder(folder)) return IZ_SAVE_BACKUP_ERROR;
#ifndef __SWITCH__
    // On Switch the pre-publication commit below covers the whole card.
    if (!sync_save_directory(direct) || !sync_save_directory(backups) || !sync_save_directory(data))
        return IZ_SAVE_BACKUP_ERROR;
#endif
    const time_t now = time(NULL);
    struct tm utc;
    char date[24], target[PATH_SIZE], stage[PATH_SIZE];
    if (!gmtime_r(&now, &utc) || !strftime(date, sizeof date, "%Y%m%d-%H%M%S", &utc)) return IZ_SAVE_BACKUP_ERROR;
    for (unsigned i = 0; i < 1000; ++i) {
        char name[32];
        snprintf(name, sizeof name, "%s-%03u", date, i);
        if (!export_paths(folder, name, stage, target)) return IZ_SAVE_BACKUP_ERROR;
        if (!lstat(target, &st)) continue;
        if (errno != ENOENT) return IZ_SAVE_BACKUP_ERROR;
        if (mkdir(stage, 0777)) {
            if (errno == EEXIST) continue;
            return IZ_SAVE_BACKUP_ERROR;
        }
        unsigned char *buffers = malloc(2 * BUFFER_SIZE);
        bool has_files = false, verified_files = false;
        const bool verified = buffers && snapshot_tree(source, stage, buffers, buffers + BUFFER_SIZE, MAX_DEPTH, true, &has_files) &&
            snapshot_tree(source, stage, buffers, buffers + BUFFER_SIZE, MAX_DEPTH, false, &verified_files) &&
            has_files == verified_files && (!digest || direct_matches(stage,digest));
        free(buffers);
        if (verified && has_files && sync_prepared_save(stage, folder) && publish_new_directory(stage, target)) {
            snprintf(label, IZ_SAVE_BACKUP_LABEL_SIZE, "direct/%s/%s", slot, name);
            return sync_save_directory(folder) ? IZ_SAVE_BACKUP_DONE : IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED;
        }
        return clear_save_stage(stage) && verified && !has_files ? IZ_SAVE_BACKUP_EMPTY : IZ_SAVE_BACKUP_ERROR;
    }
    return IZ_SAVE_BACKUP_ERROR;
}

IzSaveBackupResult iz_backup_saves(const char *self,uint64_t title,char label[IZ_SAVE_BACKUP_LABEL_SIZE]) {
    return backup_direct_slot(self,title,iz_game_direct_slot(self,title),NULL,label);
}

#include "direct_restore.inc"
#include "save_direct_probe.inc"

IzSaveBackupResult iz_save_history_export(const char *source, uint64_t title, unsigned slot, char out[IZ_HISTORY_PATH]) {
    out[0] = 0;
    title &= ~UINT64_C(0xfff);
    if (!source || !*source || !title || slot < 1 || slot > 9) return IZ_SAVE_BACKUP_ERROR;
    if (iz_save_snapshot_unconfirmed(source)) return IZ_SAVE_BACKUP_INVALID_SNAPSHOT;
    char root[PATH_SIZE], date[24], leaf[64], target[PATH_SIZE], stage[PATH_SIZE];
    time_t now = time(NULL);
    struct tm utc;
    if (!gmtime_r(&now, &utc) || !strftime(date, sizeof date, "%Y%m%d-%H%M%SZ", &utc)) return IZ_SAVE_BACKUP_ERROR;
    snprintf(root, sizeof root, "sdmc:/BreRun/exports/%016llx", (unsigned long long)title);
    if (!ensure_save_folder("sdmc:/BreRun") || !ensure_save_folder("sdmc:/BreRun/exports") ||
        !ensure_save_folder(root)) return IZ_SAVE_BACKUP_ERROR;
#ifndef __SWITCH__
    // On the console the pre-publication commit covers the entire card.
    // Host filesystems must also persist each newly linked ancestor.
    if (!sync_save_directory("sdmc:/BreRun/exports") || !sync_save_directory("sdmc:/BreRun") ||
        !sync_save_directory("sdmc:/")) return IZ_SAVE_BACKUP_ERROR;
#endif
    for (unsigned i = 0; i < 1000; ++i) {
        snprintf(leaf, sizeof leaf, "slot-%u-%s-%03u", slot, date, i);
        if (!export_paths(root, leaf, stage, target)) return IZ_SAVE_BACKUP_ERROR;
        struct stat st;
        if (!lstat(target, &st)) continue;
        if (errno != ENOENT) return IZ_SAVE_BACKUP_ERROR;
        if (!lstat(stage, &st)) continue;
        if (errno != ENOENT) return IZ_SAVE_BACKUP_ERROR;
        const IzSaveBackupResult status = export_accounts(source, root, leaf, title);
        if (status == IZ_SAVE_BACKUP_DONE || status == IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED)
            strcpy(out, target);
        return status;
    }
    return IZ_SAVE_BACKUP_ERROR;
}

static const char snapshot_seal_header[] = "BreRun pending snapshot v1";
static const char snapshot_rollback_guard[] = "BreRun sealed snapshot guard v1\n";
static const char snapshot_stage_prefix[] = ".pending-";

static bool snapshot_guard_valid(const char *tree) {
    char guard[PATH_SIZE];
    return join(guard, tree, SNAPSHOT_PENDING) && retention_text(guard, snapshot_rollback_guard);
}

static bool write_snapshot_pending(const char *tree, const char *slot, const char *name) {
    char pending[PATH_SIZE], guard[PATH_SIZE];
    char digest[65];
    if (strpbrk(slot, "\r\n") || !join(pending, tree, SNAPSHOT_SEAL) ||
        !join(guard, tree, SNAPSHOT_PENDING) || !save_tree_digest(tree, digest, 0)) return false;
    FILE *f = fopen(pending, "wx");
    if (!f) return false;
    const bool ok = fprintf(f, "%s\n%s\n%s\n%s\n", snapshot_seal_header, slot, name, digest) > 0 &&
                    !fflush(f) && !fsync(fileno(f));
    if (fclose(f) || !ok) return false;
    // Keep v166 from treating an interrupted publication as a legacy snapshot.
    // The nonempty guard distinguishes a lost seal from a v166 snapshot.
    f = fopen(guard, "wx");
    if (!f) return false;
    const bool guarded = fputs(snapshot_rollback_guard, f) >= 0 && !fflush(f) && !fsync(fileno(f));
    return !fclose(f) && guarded;
}

static bool read_snapshot_pending(const char *tree, const char *slot, const char *name,
                                  const char *leaf, char digest[65]) {
    char pending[PATH_SIZE], line[PATH_SIZE + 1];
    if (!return_directory(tree) || !join(pending, tree, leaf)) return false;
    FILE *f = snapshot_open_read(pending);
    if (!f) return false;
    bool ok = true;
    digest[0] = 0;
    if (!strcmp(leaf, SNAPSHOT_SEAL)) {
        ok = save_receipt_line(f, line, sizeof line) && !strcmp(line, snapshot_seal_header) &&
             save_receipt_line(f, line, sizeof line) && !strcmp(line, slot) &&
             save_receipt_line(f, line, sizeof line) && !strcmp(line, name) &&
             save_receipt_line(f, line, sizeof line) && strlen(line) == 64 &&
             strspn(line, "0123456789abcdef") == 64;
        if (ok) memcpy(digest, line, 65);
    }
    ok = ok && fgetc(f) == EOF && !ferror(f);
    return !fclose(f) && ok;
}

static bool sync_snapshot_preparation(const char *stage, const char *folder) {
    if (!sync_prepared_save(stage, folder)) return false;
#ifdef __SWITCH__
    return true; // The card commit included the backup folder's parent.
#else
    char parent[PATH_SIZE];
    return save_parent_directory(folder, parent) && sync_save_directory(parent);
#endif
}

static IzSaveBackupResult finish_snapshot(const char *slot, const char *folder, const char *tree,
                                         const char *name, const char *pending) {
    char flag[PATH_SIZE];
    if (!join(flag, tree, pending) ||
        (!snapshot_record(tree, name, false) && !snapshot_record(tree, name, true)) ||
        !sync_save_directory(folder))
        return IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED;
    if (!strcmp(pending, SNAPSHOT_SEAL)) {
        char guard[PATH_SIZE];
        if (!join(guard, tree, SNAPSHOT_PENDING) ||
            (snapshot_marker_may_exist(tree, SNAPSHOT_PENDING) && !retention_text(guard, snapshot_rollback_guard)) ||
            (unlink(guard) && errno != ENOENT) ||
            !sync_save_directory(tree)) return IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED;
    }
    if (unlink(flag) && errno != ENOENT) return IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED;
    // Both the payload and its record are durable. If cleanup is interrupted,
    // the flag can reappear and be confirmed again without copying the data.
    if (sync_save_directory(tree)) retain_verified_duplicates(slot, folder, tree, name);
    return IZ_SAVE_BACKUP_DONE;
}

IzSaveBackupResult iz_confirm_layered_snapshot(const char *slot, const char *name) {
    char folder[PATH_SIZE], tree[PATH_SIZE], expected[65], actual[65];
    if (!slot || !*slot || !iz_save_snapshot_name(name) ||
        !iz_game_slot_backups(slot, folder, sizeof folder) || !return_directory(folder) ||
        !join(tree, folder, name) || !return_directory(tree)) return IZ_SAVE_BACKUP_INVALID_SNAPSHOT;

    const bool sealed = snapshot_marker_may_exist(tree, SNAPSHOT_SEAL);
    const char *pending = sealed ? SNAPSHOT_SEAL : SNAPSHOT_PENDING;
    if (!read_snapshot_pending(tree, slot, name, pending, expected)) return IZ_SAVE_BACKUP_INVALID_SNAPSHOT;
    if (sealed) {
        const bool guarded = snapshot_marker_may_exist(tree, SNAPSHOT_PENDING);
        const bool genuine = guarded ? snapshot_guard_valid(tree) : snapshot_record(tree, name, false);
        if (!genuine || !save_tree_digest(tree, actual, guarded ? 2 : 1) || strcmp(actual, expected))
            return IZ_SAVE_BACKUP_INVALID_SNAPSHOT;
    } else {
        if (!return_directory(slot) || iz_save_snapshot_unconfirmed(slot)) return IZ_SAVE_BACKUP_INVALID_SNAPSHOT;
        unsigned char *buffers = malloc(2 * BUFFER_SIZE);
        if (!buffers) return IZ_SAVE_BACKUP_ERROR;
        bool has_files = false;
        const bool same = snapshot_accounts(slot, tree, buffers, buffers + BUFFER_SIZE, false, &has_files, pending);
        free(buffers);
        if (!same || !has_files) return IZ_SAVE_BACKUP_INVALID_SNAPSHOT;
    }
    if (!sync_snapshot_preparation(tree, folder)) return IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED;
    if (!read_snapshot_pending(tree, slot, name, pending, actual) || strcmp(actual, expected))
        return IZ_SAVE_BACKUP_INVALID_SNAPSHOT;
    return finish_snapshot(slot, folder, tree, name, pending);
}

static IzSaveBackupResult publish_snapshot(const char *slot, const char *folder, const char *stage,
                                          const char *target, const char *name, char *out_path) {
    if (!publish_new_directory(stage, target)) return IZ_SAVE_BACKUP_ERROR;
    strcpy(out_path, target);
    // The seal travels with the directory. A cut after rename or a failed
    // final commit must never look like an old unmarked snapshot.
    if (!sync_save_directory(folder)) return IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED;
    return finish_snapshot(slot, folder, target, name, SNAPSHOT_SEAL);
}

IzSaveBackupResult iz_snapshot_layered_saves(const char *slot, const char *attempt,
                                            char *out_path, size_t capacity) {
    if (out_path && capacity) out_path[0] = 0;
    if (!slot || !*slot || !snapshot_attempt(attempt) || !out_path || !capacity) return IZ_SAVE_BACKUP_ERROR;
    struct stat st;
    if (lstat(slot, &st)) return errno == ENOENT ? IZ_SAVE_BACKUP_EMPTY : IZ_SAVE_BACKUP_ERROR;
    if (!S_ISDIR(st.st_mode)) return IZ_SAVE_BACKUP_ERROR;
    if (iz_save_snapshot_unconfirmed(slot)) return IZ_SAVE_BACKUP_INVALID_SNAPSHOT;
    char folder[PATH_SIZE], target[PATH_SIZE], stage[PATH_SIZE];
    if (!iz_game_slot_backups(slot, folder, sizeof folder)) return IZ_SAVE_BACKUP_ERROR;
    if (mkdir(folder, 0777) && (errno != EEXIST || lstat(folder, &st) || !S_ISDIR(st.st_mode)))
        return IZ_SAVE_BACKUP_ERROR;
    for (unsigned counter = 0; counter < 1000; ++counter) {
        char name[64], pending[80];
        snprintf(name, sizeof name, "%s-%03u", attempt, counter);
        snprintf(pending, sizeof pending, "%s%s", snapshot_stage_prefix, name);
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
        const IzSaveBackupResult result = copy_and_verify_accounts(slot, stage, false);
        if (result != IZ_SAVE_BACKUP_DONE || !write_snapshot_pending(stage, slot, name)) {
            clear_save_stage(stage);
            return result == IZ_SAVE_BACKUP_EMPTY ? result : IZ_SAVE_BACKUP_ERROR;
        }
        const IzSaveBackupResult published = sync_snapshot_preparation(stage, folder) ?
            publish_snapshot(slot, folder, stage, target, name, out_path) : IZ_SAVE_BACKUP_ERROR;
        if (published == IZ_SAVE_BACKUP_ERROR && !auto_name(name)) clear_save_stage(stage);
        return published;
    }
    return IZ_SAVE_BACKUP_ERROR;
}

static bool newest_automatic_snapshot(const char *folder, char name[21]) {
    uint64_t remaining;
    DIR *dir = iz_open_save_directory(folder, &remaining);
    if (!dir) return false;
    bool complete = true;
    time_t newest = 0;
    name[0] = 0;
    while (complete) {
        const struct dirent *entry = iz_next_save_entry(dir, &remaining, &complete);
        if (!entry) break;
        if (!auto_name(entry->d_name)) continue;
        char path[PATH_SIZE];
        time_t when;
        if (!join(path, folder, entry->d_name) || !return_directory(path) ||
            !iz_save_snapshot_publication(path, entry->d_name, &when) || !when) continue;
        if (when < newest || (when == newest && strcmp(entry->d_name, name) <= 0)) continue;
        newest = when;
        memcpy(name, entry->d_name, 21);
    }
    return !closedir(dir) && complete && newest > 0;
}

static bool snapshot_target_free(const char *target) {
    char marker[PATH_SIZE];
    struct stat st;
    return lstat(target, &st) && errno == ENOENT && retention_path(marker, target, ".managed") &&
           lstat(marker, &st) && errno == ENOENT;
}

static bool snapshot_record_available(const char *path, const char *name) {
    char marker[PATH_SIZE];
    struct stat st;
    if (!retention_path(marker, path, ".managed")) return false;
    if (lstat(marker, &st)) return errno == ENOENT;
    return S_ISREG(st.st_mode) && snapshot_record(path, name, false);
}

static bool snapshot_matches_live(const char *slot, const char *tree, const char *metadata) {
    unsigned char *buffers = malloc(2 * BUFFER_SIZE);
    bool has_files = false;
    const bool match = buffers &&
        snapshot_accounts(slot, tree, buffers, buffers + BUFFER_SIZE, false, &has_files, metadata) && has_files;
    free(buffers);
    return match;
}

typedef struct {
    char tree[PATH_SIZE], target[PATH_SIZE], name[21];
    const char *marker;
    bool visible;
} PrelaunchSnapshot;

static bool pending_snapshot_matches_live(const char *slot, const PrelaunchSnapshot *snapshot, char live[65]) {
    char expected[65], actual[65];
    if (!read_snapshot_pending(snapshot->tree, slot, snapshot->name, snapshot->marker, expected)) return false;
    if (!strcmp(snapshot->marker, SNAPSHOT_PENDING))
        return snapshot->visible && !snapshot_marker_may_exist(snapshot->tree, SNAPSHOT_SEAL) &&
               snapshot_matches_live(slot, snapshot->tree, SNAPSHOT_PENDING);

    const bool guarded = snapshot_marker_may_exist(snapshot->tree, SNAPSHOT_PENDING);
    if (guarded ? !snapshot_guard_valid(snapshot->tree) :
                  !snapshot->visible || !snapshot_record(snapshot->tree, snapshot->name, false)) return false;
    if (!live[0] && !save_tree_digest(slot, live, 0)) return false;
    return !strcmp(live, expected) && save_tree_digest(snapshot->tree, actual, guarded ? 2 : 1) &&
           !strcmp(actual, expected);
}

static bool find_matching_pending_snapshot(const char *slot, const char *folder,
                                           PrelaunchSnapshot *snapshot, size_t capacity) {
    uint64_t remaining;
    DIR *dir = iz_open_save_directory(folder, &remaining);
    if (!dir) return false;
    bool complete = true;
    char live[65] = {0};
    const size_t prefix = sizeof snapshot_stage_prefix - 1;
    while (complete) {
        const struct dirent *entry = iz_next_save_entry(dir, &remaining, &complete);
        if (!entry) break;
        const bool visible = strncmp(entry->d_name, snapshot_stage_prefix, prefix) != 0;
        if (!visible && snapshot->marker) continue;
        const char *leaf = visible ? entry->d_name : entry->d_name + prefix;
        PrelaunchSnapshot candidate = {.visible = visible};
        if (!auto_name(leaf) || !join(candidate.target, folder, leaf) || strlen(candidate.target) >= capacity ||
            !join(candidate.tree, folder, entry->d_name)) continue;
        if (visible ? !iz_save_snapshot_unconfirmed(candidate.tree) || !snapshot_record_available(candidate.tree, leaf) :
                      !snapshot_target_free(candidate.target)) continue;
        memcpy(candidate.name, leaf, sizeof candidate.name);
        candidate.marker = visible && !snapshot_marker_may_exist(candidate.tree, SNAPSHOT_SEAL) ?
            SNAPSHOT_PENDING : SNAPSHOT_SEAL;
        if (!pending_snapshot_matches_live(slot, &candidate, live)) continue;
        *snapshot = candidate;
        if (visible) break;
    }
    return !closedir(dir) && complete;
}

static IzSaveBackupResult resume_prelaunch_snapshot(const char *slot, const char *folder,
                                                    const PrelaunchSnapshot *snapshot, char *out_path) {
    if (!sync_snapshot_preparation(snapshot->tree, folder)) {
        if (!snapshot->visible) return IZ_SAVE_BACKUP_ERROR;
        strcpy(out_path, snapshot->tree);
        return IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED;
    }
    char live[65] = {0};
    if (!return_directory(slot) || iz_save_snapshot_unconfirmed(slot)) return IZ_SAVE_BACKUP_ERROR;
    // History may finish the same visible snapshot while this attempt is syncing.
    if (snapshot->visible && !iz_save_snapshot_unconfirmed(snapshot->tree)) {
        time_t when;
        if (!return_directory(snapshot->tree) ||
            !iz_save_snapshot_publication(snapshot->tree, snapshot->name, &when) || !when ||
            !snapshot_matches_live(slot, snapshot->tree, NULL)) return IZ_SAVE_BACKUP_ERROR;
        strcpy(out_path, snapshot->tree);
        return IZ_SAVE_BACKUP_DONE;
    }
    if (!pending_snapshot_matches_live(slot, snapshot, live)) return IZ_SAVE_BACKUP_ERROR;
    if (snapshot->visible) {
        strcpy(out_path, snapshot->tree);
        return finish_snapshot(slot, folder, snapshot->tree, snapshot->name, snapshot->marker);
    }
    if (!snapshot_target_free(snapshot->target)) return IZ_SAVE_BACKUP_ERROR;
    return publish_snapshot(slot, folder, snapshot->tree, snapshot->target, snapshot->name, out_path);
}

IzSaveBackupResult iz_prepare_prelaunch_snapshot(const char *slot, const char *attempt,
                                               char *out_path, size_t capacity, bool *reused) {
    if (reused) *reused = false;
    if (out_path && capacity) out_path[0] = 0;
    if (!slot || !*slot || !attempt || strlen(attempt) != 16 || strspn(attempt, "0123456789abcdefABCDEF") != 16 ||
        !out_path || !capacity) return IZ_SAVE_BACKUP_ERROR;

    char folder[PATH_SIZE], tree[PATH_SIZE], name[21];
    if (!return_directory(slot) || iz_save_snapshot_unconfirmed(slot) ||
        !iz_game_slot_backups(slot, folder, sizeof folder) || !return_directory(folder))
        return iz_snapshot_layered_saves(slot, attempt, out_path, capacity);
    if (newest_automatic_snapshot(folder, name) && join(tree, folder, name) && strlen(tree) < capacity) {
        time_t when;
        if (snapshot_matches_live(slot, tree, NULL) && sync_snapshot_preparation(tree, folder) && return_directory(tree) &&
            iz_save_snapshot_publication(tree, name, &when) && when) {
            strcpy(out_path, tree);
            if (reused) *reused = true;
            return IZ_SAVE_BACKUP_DONE;
        }
    }
    PrelaunchSnapshot snapshot = {0};
    if (!find_matching_pending_snapshot(slot, folder, &snapshot, capacity)) return IZ_SAVE_BACKUP_ERROR;
    if (snapshot.marker) {
        const IzSaveBackupResult result = resume_prelaunch_snapshot(slot, folder, &snapshot, out_path);
        if (reused) *reused = result == IZ_SAVE_BACKUP_DONE;
        return result;
    }
    return iz_snapshot_layered_saves(slot, attempt, out_path, capacity);
}

/* The library can inspect existing Switch 1 logs in every build. */
bool iz_switch1_data_location(const char *self, uint64_t title, char *out, size_t capacity) {
    return iz_title_data_path(self, title, "nsz-", "", false, out, capacity);
}

#ifdef IZ_HAS_SWITCH1
bool iz_switch1_layered_location(const char *self, uint64_t title, char *out, size_t capacity) {
    return iz_title_data_path(self, title, "nsz-", "-layeredfs", true, out, capacity);
}

bool iz_switch1_save_source(const char *self, uint64_t title, char *out, size_t capacity) {
    char data[704];
    if (!iz_switch1_data_location(self, title, data, sizeof data) || !iz_direct_slots_ready(data) ||
        !iz_direct_slot_path(data, iz_game_direct_slot(self, title), out, capacity)) return false;
    struct stat st;
    if (!lstat(out, &st)) return S_ISDIR(st.st_mode);
    return errno == ENOENT;
}

bool iz_switch1_data_path(const char *self, uint64_t title, char *out, size_t capacity) {
    return iz_app_data_prepare(self) && iz_switch1_data_location(self, title, out, capacity) &&
           iz_game_layout_prepare(out);
}
#endif

IzSaveBackupResult iz_save_stage_home(const char *data,unsigned number,bool direct,IzStageHomeSave pass,void *context) {
    char target[PATH_SIZE],parent[PATH_SIZE],stage[PATH_SIZE];
    struct stat status;
    if (!data || !pass || !iz_game_layout_prepare(data) ||
        !(direct ? iz_direct_slot_path : iz_game_slot_path)(data,number,target,sizeof target) ||
        !lstat(target,&status) || errno!=ENOENT ||
        !save_parent_directory(target,parent) || (direct && !iz_direct_slots_ready(data)) ||
        !create_staging_directory(stage,direct ? data : parent,".home-copy-"))
        return IZ_SAVE_BACKUP_ERROR;
    if (!pass(context,stage,false) || !sync_prepared_save(stage,parent) ||
        !pass(context,stage,true) || !publish_new_directory(stage,target)) {
        clear_save_stage(stage);
        return IZ_SAVE_BACKUP_ERROR;
    }
    return sync_save_directory(parent) && sync_save_directory(data) ?
        IZ_SAVE_BACKUP_DONE : IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED;
}

#if defined(__SWITCH__) || defined(BR_SAVE_ZIP)
#include "save_zip.inc"
#include "save_download.inc"
#if defined(__SWITCH__) || defined(BR_SAVE_DAV)
#include "save_dav.inc"
#endif
#endif
