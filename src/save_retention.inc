/* Included by save_backup.c so prelaunch snapshots and manual history use the
 * same verification and no-replace semantics. Older, unmarked snapshots keep
 * their original retention behavior. */
#include "save_history.h"

static const char auto_signature[] = "BreRun automatic snapshot v1\n";
static const char copy_signature[] = "BreRun verified snapshot v1\n";
#define SNAPSHOT_PENDING ".brerun-snapshot-pending"
#define SNAPSHOT_SEAL ".brerun-snapshot-seal"

static bool retention_path(char out[PATH_SIZE], const char *path, const char *suffix) {
    const int n = snprintf(out, PATH_SIZE, "%s%s", path, suffix);
    return n > 0 && n < PATH_SIZE;
}

static bool retention_text(const char *file, const char *expected) {
    FILE *f = snapshot_open_read(file);
    if (!f) return false;
    char data[64];
    size_t n = fread(data, 1, sizeof data, f);
    bool ok = !ferror(f) && n == strlen(expected) && !memcmp(data, expected, n);
    return !fclose(f) && ok;
}

unsigned iz_save_retention(const char *slot) {
    char config[PATH_SIZE];
    if (!retention_path(config, slot, ".retention")) return 0;
    struct stat st;
    if (lstat(config, &st) && errno == ENOENT && !retention_path(config, slot, ".retention.previous")) return 0;
    if (retention_text(config, "BreRun duplicates v1 keep=5\n")) return 5;
    if (retention_text(config, "BreRun duplicates v1 keep=10\n")) return 10;
    return 0;
}

static bool write_retention(const char *slot, unsigned keep) {
    if (keep && keep != 5 && keep != 10) return false;
    char config[PATH_SIZE], previous[PATH_SIZE], temp[PATH_SIZE];
    if (!retention_path(config, slot, ".retention") || !retention_path(previous, slot, ".retention.previous") ||
        !retention_path(temp, slot, ".retention.tmp")) return false;
    struct stat st;
    const bool active = !lstat(config, &st);
    if (active ? !S_ISREG(st.st_mode) : errno != ENOENT) return false;
    const int fd = iz_save_metadata_create_temp(temp);
    if (fd < 0) return false;
    char data[48];
    int n = snprintf(data, sizeof data, "BreRun duplicates v1 keep=%u\n", keep);
    bool ok = n > 0 && write(fd, data, n) == n && !fsync(fd);
    if (close(fd)) ok = false;
    return iz_finish_config(config, previous, temp, active, ok);
}

bool iz_save_set_retention(const char *slot, unsigned keep) {
    if (!iz_save_metadata_begin()) return false;
    bool ok = write_retention(slot, keep);
    iz_save_metadata_end();
    return ok;
}

static bool auto_name(const char *name) {
    return strlen(name) == 20 && name[16] == '-' && strspn(name, "0123456789abcdefABCDEF") == 16 &&
           strspn(name + 17, "0123456789") == 3;
}

bool iz_save_retired_snapshot_name(const char *name) {
    static const char prefix[] = ".retired-";
    return name && !strncmp(name, prefix, sizeof prefix - 1) && auto_name(name + sizeof prefix - 1);
}

static bool snapshot_marker(const char *path, const char *suffix, const char *signature, bool create) {
    char marker[PATH_SIZE];
    if (!retention_path(marker, path, suffix)) return false;
    if (!create) return retention_text(marker, signature);
    int fd = open(marker, O_CREAT | O_EXCL | O_WRONLY, 0666);
    if (fd < 0) return false;
    const size_t n = strlen(signature);
    bool ok = write(fd, signature, n) == (ssize_t)n && !fsync(fd);
    if (close(fd)) ok = false;
    if (!ok) unlink(marker);
    return ok;
}

static bool marked_auto(const char *path, bool create) {
    return snapshot_marker(path, ".managed", auto_signature, create);
}

static bool snapshot_record(const char *path, const char *name, bool create) {
    return auto_name(name) ? marked_auto(path, create) : snapshot_marker(path, ".verified", copy_signature, create);
}

static bool snapshot_marker_may_exist(const char *path, const char *leaf) {
    char pending[PATH_SIZE];
    struct stat st;
    return !join(pending, path, leaf) || !lstat(pending, &st) || errno != ENOENT;
}

bool iz_save_snapshot_unconfirmed(const char *path) {
    return snapshot_marker_may_exist(path, SNAPSHOT_SEAL) || snapshot_marker_may_exist(path, SNAPSHOT_PENDING);
}

static bool returned_history_name(const char *name);
static bool returned_history_time(const char *path, const char *name, time_t *when);

bool iz_save_snapshot_publication(const char *path, const char *name, time_t *when) {
    *when = 0;
    if (iz_save_snapshot_unconfirmed(path)) return true;
    if (returned_history_name(name)) {
        // Only this generation's internal proof confirms the returned-slot publication.
        returned_history_time(path, name, when);
        return true;
    }
    const bool automatic = auto_name(name);
    char marker[PATH_SIZE]; struct stat st;
    if (!retention_path(marker, path, automatic ? ".managed" : ".verified")) return false;
    if (lstat(marker, &st)) return errno == ENOENT;
    if (!S_ISREG(st.st_mode) || st.st_mtime <= 0 ||
        !retention_text(marker, automatic ? auto_signature : copy_signature)) return false;
    *when = st.st_mtime;
    return true;
}

static bool disposable(const char *path) {
    if (iz_save_snapshot_unconfirmed(path)) return false;
    const char *const guards[] = {".pin", ".label", ".label.previous", ".label.tmp"};
    struct stat st;
    for (size_t i = 0; i < sizeof guards / sizeof guards[0]; ++i) {
        char marker[PATH_SIZE];
        if (!retention_path(marker, path, guards[i]) || !lstat(marker, &st) || errno != ENOENT) return false;
    }
    return marked_auto(path, false);
}

static bool only_account_dirs(const char *path) {
    struct stat st;
    if (lstat(path, &st) || !S_ISDIR(st.st_mode)) return false;
    // Account comparison intentionally ignores unrelated root files. Require a
    // complete independent listing before declaring an entire tree disposable.
    uint64_t remaining;
    DIR *dir = iz_open_save_directory(path, &remaining);
    if (!dir) return false;
    bool ok = true;
    while (ok) {
        const struct dirent *entry = iz_next_save_entry(dir, &remaining, &ok);
        if (!entry) break;
        char child[PATH_SIZE];
        ok = snapshot_root(path, entry->d_name) && join(child, path, entry->d_name) &&
             !lstat(child, &st) && S_ISDIR(st.st_mode);
    }
    return !closedir(dir) && ok;
}

typedef struct { char name[21]; time_t date; } RetentionItem;

static int retention_newest(const void *a, const void *b) {
    const RetentionItem *x = a, *y = b;
    if (x->date != y->date) return x->date > y->date ? -1 : 1;
    return strcmp(y->name, x->name);
}

static void trim_duplicate(const char *folder, const char *latest, const char *name, unsigned char *buffers) {
    char old[PATH_SIZE], hidden[PATH_SIZE], leaf[40], marker[PATH_SIZE];
    snprintf(leaf, sizeof leaf, ".retired-%s", name);
    if (!join(old, folder, name) || !join(hidden, folder, leaf) || !disposable(old) || !only_account_dirs(old)) return;
    bool has_files = false;
    if (!snapshot_accounts(old, latest, buffers, buffers + BUFFER_SIZE, false, &has_files, NULL) || !has_files ||
        !disposable(old) || !publish_new_directory(old, hidden)) return;
    // The old folder may have changed between the comparison and its rename.
    // Recheck the exact tree now parked for removal. A failed check restores
    // its original name only if that name is still free.
    struct stat status;
    has_files = false;
    if (!only_account_dirs(hidden) || !marked_auto(latest, false) || iz_save_snapshot_unconfirmed(latest) ||
        !snapshot_accounts(hidden, latest, buffers, buffers + BUFFER_SIZE, false, &has_files, NULL) || !has_files ||
        !disposable(old) || !lstat(old, &status) || errno != ENOENT) {
        publish_new_directory(hidden, old);
        return;
    }
    /* On interruption the verified survivor remains visible. Hide the retired
     * tree before unlinking, so a partially deleted generation cannot be restored. */
    if (remove_save_contents(hidden, MAX_DEPTH + 1) && !rmdir(hidden) &&
        retention_path(marker, old, ".managed") && retention_text(marker, auto_signature)) unlink(marker);
}

static void retain_verified_duplicates(const char *slot, const char *folder, const char *target, const char *name) {
    if (!auto_name(name)) return;
    unsigned keep = iz_save_retention(slot);
    if (!keep) return;
    uint64_t remaining;
    DIR *dir = iz_open_save_directory(folder, &remaining);
    if (!dir) return;
    RetentionItem *items = NULL;
    size_t count = 0, capacity = 0;
    bool ok = true;
    while (ok) {
        const struct dirent *e = iz_next_save_entry(dir, &remaining, &ok);
        if (!e) break;
        if (!auto_name(e->d_name) || !strcmp(e->d_name, name)) continue;
        char path[PATH_SIZE];
        struct stat st;
        if (!join(path, folder, e->d_name) || lstat(path, &st)) { ok = false; break; }
        if (!S_ISDIR(st.st_mode) || iz_save_snapshot_unconfirmed(path) || !marked_auto(path, false)) continue;
        if (count == capacity) {
            if (capacity > SIZE_MAX / 2 / sizeof *items) { ok = false; break; }
            capacity = capacity ? 2 * capacity : 16;
            void *next = realloc(items, capacity * sizeof *items);
            if (!next) { ok = false; break; }
            items = next;
        }
        memcpy(items[count].name, e->d_name, sizeof items[count].name);
        items[count++].date = st.st_mtime;
    }
    if (closedir(dir)) ok = false;
    if (ok && count >= keep && only_account_dirs(target)) {
        qsort(items, count, sizeof *items, retention_newest);
        unsigned char *buffers = malloc(2 * BUFFER_SIZE);
        if (buffers) {
            for (size_t i = keep - 1; i < count; ++i) trim_duplicate(folder, target, items[i].name, buffers);
            free(buffers);
        }
    }
    free(items);
}
