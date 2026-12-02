#include "save_history.h"
#include "save_backup.h"
#include "layered/save_slot.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

static bool path_join(char out[IZ_HISTORY_PATH], const char *dir, const char *leaf) {
    if (!leaf[0] || !strcmp(leaf, ".") || !strcmp(leaf, "..") || strpbrk(leaf, "/\\:")) return false;
    const int n = snprintf(out, IZ_HISTORY_PATH, "%s/%s", dir, leaf);
    return n > 0 && n < IZ_HISTORY_PATH;
}

static bool backup_dir(char out[IZ_HISTORY_PATH], const char *slot) {
    const int n = snprintf(out, IZ_HISTORY_PATH, "%s.backups", slot);
    return n > 0 && n < IZ_HISTORY_PATH;
}

static bool is_generation(const char *name) {
    size_t n = strlen(name);
    if (n < 5 || n >= IZ_HISTORY_NAME || name[n - 4] != '-') return false;
    for (size_t i = 0; i < n; ++i) {
        char c = name[i];
        if (c >= '0' && c <= '9') continue;
        if (i >= n - 3 || !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || c == '_'))
            return false;
    }
    return true;
}

static bool pin_path(const char *path, char marker[IZ_HISTORY_PATH]) {
    const char *leaf = strrchr(path, '/');
    if (!leaf || !is_generation(leaf + 1) || (size_t)(leaf - path) < sizeof ".backups" - 1 ||
        strncmp(leaf - (sizeof ".backups" - 1), ".backups", sizeof ".backups" - 1)) return false;
    int n = snprintf(marker, IZ_HISTORY_PATH, "%s.pin", path);
    return n > 0 && n < IZ_HISTORY_PATH;
}

bool iz_save_history_is_pinned(const char *path) {
    char marker[IZ_HISTORY_PATH];
    struct stat st;
    return !pin_path(path, marker) || !lstat(marker, &st) || errno != ENOENT;
}

bool iz_save_history_set_pin(const char *path, bool pinned) {
    const char signature[] = "BreRun snapshot pin v1\n";
    char marker[IZ_HISTORY_PATH];
    struct stat st;
    if (!pin_path(path, marker) || lstat(path, &st) || !S_ISDIR(st.st_mode)) return false;
    if (pinned) {
        int fd = open(marker, O_CREAT | O_EXCL | O_WRONLY, 0666);
        if (fd < 0) return false;
        bool ok = write(fd, signature, sizeof signature-1) == (ssize_t)sizeof signature-1 && !fsync(fd);
        if (close(fd)) ok = false;
        if (!ok) unlink(marker);
        return ok;
    }
    if (lstat(marker, &st) || !S_ISREG(st.st_mode) || st.st_size != (off_t)sizeof signature-1) return false;
    FILE *f = fopen(marker, "rb");
    if (!f) return false;
    char actual[sizeof signature];
    bool ok = fread(actual, 1, sizeof actual, f) == sizeof signature - 1 && !ferror(f) &&
              !memcmp(actual, signature, sizeof signature - 1);
    if (fclose(f)) ok = false;
    return ok && !unlink(marker);
}

static bool is_uid(const char *name) {
    return strlen(name) == 32 && strspn(name, "0123456789abcdefABCDEF") == 32;
}

static bool next_entry(DIR *dir, struct dirent **entry) {
    errno = 0;
    *entry = readdir(dir);
    return *entry || errno == 0;
}

static bool add_generation(IzSaveHistory *h, const char *name, const char *path, time_t created, size_t *capacity) {
    if (h->count == *capacity) {
        if (*capacity > SIZE_MAX / 2 / sizeof *h->items) return false;
        size_t next = *capacity ? *capacity * 2 : 16;
        void *items = realloc(h->items, next * sizeof *h->items);
        if (!items) return false;
        h->items = items;
        *capacity = next;
    }
    IzSaveGeneration *item = &h->items[h->count++];
    *item = (IzSaveGeneration){.source = (unsigned)h->sources - 1, .created = created};
    strcpy(item->name, name);
    iz_save_history_read_label(path, item->label);
    item->pinned = name[0] && iz_save_history_is_pinned(path);
    return true;
}

static bool scan_slot(IzSaveHistory *h, const char *root, const char *leaf, size_t *capacity,
                      IzSaveContinue run, void *context) {
    if (run && !run(context)) return false;
    char *slot = h->slots[h->sources++];
    char folder[IZ_HISTORY_PATH];
    if (!path_join(slot, root, leaf) || !backup_dir(folder, slot)) return false;
    struct stat st;
    if (!lstat(slot, &st)) {
        if (!S_ISDIR(st.st_mode) || !add_generation(h, "", slot, st.st_mtime, capacity)) return false;
    } else if (errno != ENOENT) return false;
    if (lstat(folder, &st)) return errno == ENOENT;
    if (!S_ISDIR(st.st_mode)) return false;
    DIR *dir = opendir(folder);
    if (!dir) return false;
    bool ok;
    struct dirent *entry;
    while ((ok = (!run || run(context)) && next_entry(dir, &entry)) && entry) {
        if (!is_generation(entry->d_name)) continue;
        char path[IZ_HISTORY_PATH];
        if (!path_join(path, folder, entry->d_name) || lstat(path, &st)) { ok = false; break; }
        if (S_ISDIR(st.st_mode) && !add_generation(h, entry->d_name, path, st.st_mtime, capacity)) { ok = false; break; }
    }
    return !closedir(dir) && ok;
}

static int generation_order(const void *a, const void *b) {
    const IzSaveGeneration *x = a, *y = b;
    if (!x->name[0] != !y->name[0]) return x->name[0] ? 1 : -1;
    if (x->name[0] && x->created != y->created) return x->created > y->created ? -1 : 1;
    if (x->source != y->source) return x->source < y->source ? -1 : 1;
    return strcmp(y->name, x->name);
}

void iz_save_history_free(IzSaveHistory *h) {
    free(h->items);
    *h = (IzSaveHistory){0};
}

bool iz_save_history_list_checked(const char roots[][IZ_HISTORY_PATH], size_t count, unsigned slot, IzSaveHistory *h,
                                  IzSaveContinue run, void *context) {
    iz_save_history_free(h);
    if (!count || count > IZ_HISTORY_ROOTS || slot < 1 || slot > 9) return false;
    size_t capacity = 0;
    char leaf[20];
    snprintf(leaf, sizeof leaf, "save-lfs-%u", slot);
    const char *primary = leaf, *alternate = "save-lfs";
    if (slot == 1) {
        char path[IZ_HISTORY_PATH];
        if (!iz_layered_slot_path(roots[0], slot, path, sizeof path)) return false;
        if (!strcmp(strrchr(path, '/') + 1, alternate)) {
            primary = alternate;
            alternate = leaf;
        }
    }
    for (size_t i = 0; i < count; ++i) {
        if (!scan_slot(h, roots[i], i ? leaf : primary, &capacity, run, context) ||
            (slot == 1 && !scan_slot(h, roots[i], i ? "save-lfs" : alternate, &capacity, run, context))) {
            iz_save_history_free(h);
            return false;
        }
    }
    if (run && !run(context)) {
        iz_save_history_free(h);
        return false;
    }
    if (h->count > 1) qsort(h->items, h->count, sizeof *h->items, generation_order);
    return true;
}

bool iz_save_history_list(const char roots[][IZ_HISTORY_PATH], size_t count, unsigned slot, IzSaveHistory *h) {
    return iz_save_history_list_checked(roots, count, slot, h, NULL, NULL);
}

static bool absent(const char *path, bool *free_slot) {
    struct stat st;
    if (lstat(path, &st)) return errno == ENOENT;
    *free_slot = false;
    return true;
}

bool iz_save_free_slots(const char roots[][IZ_HISTORY_PATH], size_t count, unsigned *available) {
    *available = 0;
    if (!count || count > IZ_HISTORY_ROOTS) return false;
    for (unsigned number = 1; number <= 9; ++number) {
        bool unused = true;
        char leaf[32], path[IZ_HISTORY_PATH], backups[IZ_HISTORY_PATH];
        for (size_t i = 0; i < count && unused; ++i) {
            snprintf(leaf, sizeof leaf, "save-lfs-%u", number);
            if (!path_join(path, roots[i], leaf) || !backup_dir(backups, path) ||
                !absent(path, &unused) || !absent(backups, &unused)) return false;
            /* Hidden staging from interrupted restores is separate from slots
             * and backups, and does not reserve a destination after reopening. */
            if (number == 1 && (!path_join(path, roots[i], "save-lfs") || !backup_dir(backups, path) ||
                                !absent(path, &unused) || !absent(backups, &unused))) return false;
        }
        if (unused) *available |= 1u << number;
    }
    return true;
}

bool iz_save_history_path(const IzSaveHistory *h, size_t index, char out[IZ_HISTORY_PATH]) {
    if (index >= h->count || h->items[index].source >= h->sources) return false;
    const IzSaveGeneration *g = &h->items[index];
    const char *slot = h->slots[g->source];
    if (!g->name[0]) { strcpy(out, slot); return true; }
    char folder[IZ_HISTORY_PATH];
    return is_generation(g->name) && backup_dir(folder, slot) && path_join(out, folder, g->name);
}

static bool measure(const char *path, unsigned depth, IzSaveProfile *p, IzSaveContinue run, void *context) {
    if (!depth) return false;
    DIR *dir = opendir(path);
    if (!dir) return false;
    struct dirent *entry;
    bool ok;
    while ((ok = (!run || run(context)) && next_entry(dir, &entry)) && entry) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        struct stat st;
        char child[IZ_HISTORY_PATH];
        if (!path_join(child, path, entry->d_name) || lstat(child, &st)) { ok = false; break; }
        if (S_ISDIR(st.st_mode)) { if (!measure(child, depth - 1, p, run, context)) { ok = false; break; } }
        else if (S_ISREG(st.st_mode) && st.st_size >= 0 && UINT64_MAX - p->bytes >= (uint64_t)st.st_size) {
            p->bytes += st.st_size;
            ++p->files;
            if (st.st_mtime > p->modified) p->modified = st.st_mtime;
        } else { ok = false; break; }
    }
    return !closedir(dir) && ok;
}

static int profile_order(const void *a, const void *b) {
    return strcmp(((const IzSaveProfile *)a)->uid, ((const IzSaveProfile *)b)->uid);
}

void iz_save_profiles_free(IzSaveProfiles *p) {
    free(p->items);
    *p = (IzSaveProfiles){0};
}

static bool scan_profiles(const char *path, IzSaveProfiles *profiles, time_t *latest, IzSaveContinue run, void *context) {
    struct stat st;
    if (lstat(path, &st)) return latest && errno == ENOENT;
    if (!S_ISDIR(st.st_mode)) return false;
    DIR *dir = opendir(path);
    if (!dir) return false;
    struct dirent *entry;
    bool ok;
    while ((ok = (!run || run(context)) && next_entry(dir, &entry)) && entry) {
        if (!is_uid(entry->d_name)) continue;
        char user[IZ_HISTORY_PATH];
        IzSaveProfile p = {0};
        if (!path_join(user, path, entry->d_name) || lstat(user, &st) || !S_ISDIR(st.st_mode) ||
            !measure(user, 64, &p, run, context)) { ok = false; break; }
        if (latest) {
            if (p.files && p.modified <= 0) { ok = false; break; }
            if (p.modified > *latest) *latest = p.modified;
            continue;
        }
        if (profiles->count >= SIZE_MAX / sizeof p) { ok = false; break; }
        void *items = realloc(profiles->items, (profiles->count + 1) * sizeof p);
        if (!items) { ok = false; break; }
        profiles->items = items;
        strcpy(p.uid, entry->d_name);
        profiles->items[profiles->count++] = p;
    }
    if (closedir(dir)) ok = false;
    return ok;
}

bool iz_save_history_profiles_checked(const char *path, IzSaveProfiles *profiles, IzSaveContinue run, void *context) {
    iz_save_profiles_free(profiles);
    if (!scan_profiles(path, profiles, NULL, run, context)) { iz_save_profiles_free(profiles); return false; }
    if (profiles->count > 1) qsort(profiles->items, profiles->count, sizeof *profiles->items, profile_order);
    return true;
}

bool iz_save_history_profiles(const char *path, IzSaveProfiles *profiles) {
    return iz_save_history_profiles_checked(path, profiles, NULL, NULL);
}

bool iz_save_slot_modified(const char *path, time_t *latest, IzSaveContinue run, void *context) {
    time_t when = 0;
    bool ok = scan_profiles(path, NULL, &when, run, context);
    *latest = ok ? when : 0;
    return ok;
}

static bool published_in(const char *root, const char *leaf, time_t *latest, bool *unconfirmed,
                         IzSaveContinue run, void *context) {
    char slot[IZ_HISTORY_PATH], backups[IZ_HISTORY_PATH];
    struct stat st;
    if (!path_join(slot, root, leaf) || !backup_dir(backups, slot)) return false;
    if (lstat(backups, &st)) return errno == ENOENT;
    if (!S_ISDIR(st.st_mode)) return false;
    DIR *dir = opendir(backups);
    if (!dir) return false;
    bool ok;
    struct dirent *entry;
    while ((ok = (!run || run(context)) && next_entry(dir, &entry)) && entry) {
        if (!is_generation(entry->d_name)) continue;
        char path[IZ_HISTORY_PATH];
        if (!path_join(path, backups, entry->d_name) || lstat(path, &st)) { ok = false; break; }
        if (!S_ISDIR(st.st_mode)) continue;
        time_t when = 0;
        if (!iz_save_snapshot_publication(path, entry->d_name, &when)) { ok = false; break; }
        if (!when) *unconfirmed = true;
        if (when > *latest) *latest = when;
    }
    return !closedir(dir) && ok;
}

bool iz_save_latest_snapshot(const char roots[][IZ_HISTORY_PATH], size_t count, unsigned slot, time_t *latest,
                             bool *unconfirmed, IzSaveContinue run, void *context) {
    *latest = 0; *unconfirmed = false;
    if (!count || count > IZ_HISTORY_ROOTS || slot < 1 || slot > 9) return false;
    char leaf[20];
    snprintf(leaf, sizeof leaf, "save-lfs-%u", slot);
    for (size_t i = 0; i < count; ++i) {
        if (!published_in(roots[i], leaf, latest, unconfirmed, run, context) ||
            (slot == 1 && !published_in(roots[i], "save-lfs", latest, unconfirmed, run, context))) {
            *latest = 0; *unconfirmed = false; return false;
        }
    }
    return true;
}

bool iz_save_history_has_space(const char *source, const char *volume_directory, bool *enough) {
    *enough = false;
    IzSaveProfiles profiles = {0};
    struct statvfs space;
    if (statvfs(volume_directory, &space) || !(space.f_frsize || space.f_bsize) ||
        !iz_save_history_profiles(source, &profiles)) return false;
    uint64_t bytes = 0;
    bool ok = true;
    for (size_t i = 0; i < profiles.count; ++i) {
        if (UINT64_MAX - bytes < profiles.items[i].bytes) { ok = false; break; }
        bytes += profiles.items[i].bytes;
    }
    const uint64_t block = space.f_frsize ? space.f_frsize : space.f_bsize;
    *enough = ok && bytes / block + (bytes % block != 0) <= space.f_bavail;
    iz_save_profiles_free(&profiles);
    return ok;
}

static bool ensure_folder(const char *path) {
    struct stat st;
    return !mkdir(path, 0777) || (errno == EEXIST && !lstat(path, &st) && S_ISDIR(st.st_mode));
}

bool iz_save_history_export(const char *source, uint64_t title, unsigned slot, char out[IZ_HISTORY_PATH]) {
    out[0] = 0;
    title &= ~UINT64_C(0xfff);
    if (!title || slot < 1 || slot > 9) return false;
    char root[IZ_HISTORY_PATH], date[24], leaf[64], target[IZ_HISTORY_PATH], pending[IZ_HISTORY_PATH];
    time_t now = time(NULL);
    struct tm utc;
    if (!gmtime_r(&now, &utc) || !strftime(date, sizeof date, "%Y%m%d-%H%M%SZ", &utc)) return false;
    snprintf(root, sizeof root, "sdmc:/BreRun/exports/%016llx", (unsigned long long)title);
    if (!ensure_folder("sdmc:/BreRun") || !ensure_folder("sdmc:/BreRun/exports") || !ensure_folder(root)) return false;
    for (unsigned i = 0; i < 1000; ++i) {
        char stage[80];
        snprintf(leaf, sizeof leaf, "slot-%u-%s-%03u", slot, date, i);
        snprintf(stage, sizeof stage, ".pending-%s", leaf);
        bool unused = true;
        if (!path_join(target, root, leaf) || !path_join(pending, root, stage) || !absent(target, &unused) ||
            !absent(pending, &unused)) return false;
        if (!unused) continue;
        if (iz_export_save_accounts_new(source, root, leaf) != IZ_SAVE_BACKUP_DONE) return false;
        strcpy(out, target);
        return true;
    }
    return false;
}
