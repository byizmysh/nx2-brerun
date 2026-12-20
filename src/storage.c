#include "install_layout.h"
#include "storage.h"
#include "layered/bridge.h"
#include "nup_parts.h"
#include "save_history.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

typedef struct { bool (*stop)(void *); void *context; } StorageWatch;
static bool stopping(const StorageWatch *w) {
    return w->stop && w->stop(w->context);
}

static bool storage_path(char out[512], const char *root, const char *leaf) {
    if (!root || !*root || !leaf || !*leaf || !strcmp(leaf, ".") || !strcmp(leaf, "..") || strpbrk(leaf, "/\\:"))
        return false;
    const int n = snprintf(out, 512, "%s/%s", root, leaf);
    return n > 0 && n < 512;
}

static bool storage_tree(const StorageWatch *watch, const char *path, unsigned left, IzStorageUsage *usage, bool optional) {
    if (stopping(watch)) return false;
    struct stat st;
    if (lstat(path, &st)) return optional && errno == ENOENT;
    if (S_ISREG(st.st_mode)) {
        if (st.st_size < 0 || (uint64_t)st.st_size > UINT64_MAX - usage->bytes || usage->files == UINT64_MAX) return false;
        usage->bytes += st.st_size;
        ++usage->files;
        return true;
    }
    if (!left || !S_ISDIR(st.st_mode)) return false;
    DIR *dir = opendir(path);
    if (!dir) return false;
    bool ok = true;
    for (;;) {
        if (stopping(watch)) { closedir(dir); return false; }
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) { if (errno) ok = false; break; }
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        char child[512];
        if (!storage_path(child, path, entry->d_name) || !storage_tree(watch, child, left - 1, usage, false)) ok = false;
    }
    return !closedir(dir) && ok;
}

static void add_usage(const StorageWatch *watch, IzStorageUsage *usage, const char *root, const char *leaf) {
    char path[512];
    if (!storage_path(path, root, leaf) || !storage_tree(watch, path, 64, usage, true)) usage->incomplete = true;
}

static void source_usage(const StorageWatch *watch, const char *source, IzStorageUsage *usage) {
    if (!source || !*source) { usage->incomplete = true; return; }
    NupPartName layout;
    if (!nup_part_start(source, &layout)) {
        usage->incomplete = !storage_tree(watch, source, 64, usage, false);
        return;
    }
    bool gap = false;
    unsigned parts = layout.limit - layout.first;
    if (parts > NUP_PART_LIMIT) parts = NUP_PART_LIMIT;
    for (unsigned i = 0; i < parts; ++i) {
        if (stopping(watch)) { usage->incomplete = true; return; }
        char part[512];
        struct stat st;
        if (!nup_part_path(source, &layout, i, part, sizeof part)) { usage->incomplete = true; break; }
        if (lstat(part, &st)) {
            if (errno != ENOENT || !i) usage->incomplete = true;
            gap = true;
            continue;
        }
        if (gap || !S_ISREG(st.st_mode)) usage->incomplete = true;
        if (!storage_tree(watch, part, 64, usage, false)) usage->incomplete = true;
    }
}

// A game opened from its prepared folder is already in Selected game files.
// Match the same path on FAT, including a possible trailing separator.
static bool storage_same_path(const char *path, const char *other) {
    if (!other || !*other) return false;
    size_t len = strlen(path), n = strlen(other);
    while (len && path[len - 1] == '/') --len;
    while (n && other[n - 1] == '/') --n;
    return len == n && !strncasecmp(path, other, n);
}

static bool storage_copy_name(const char *name, const char *id, bool switch1) {
    if (strncasecmp(name, id, 16)) return false;
    if (!switch1 && !name[16]) return true;
    const size_t digits = switch1 ? 16 : 64;
    return name[16] == '-' && strlen(name + 17) == digits &&
           strspn(name + 17, "0123456789abcdefABCDEF") == digits;
}

static void prepared_sizes(const StorageWatch *watch, const char *id, bool switch1, const char *source,
                           const char *imported, IzStorageUsage *usage) {
    const char *root = switch1 ? IZ_SWITCH_STAGE_ROOT : IZ_SHARED_DATA "/games";
    if (stopping(watch)) { usage->incomplete = true; return; }
    DIR *dir = opendir(root);
    if (!dir) { if (errno != ENOENT) usage->incomplete = true; return; }
    for (;;) {
        if (stopping(watch)) { usage->incomplete = true; break; }
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) { if (errno) usage->incomplete = true; break; }
        if (!storage_copy_name(entry->d_name, id, switch1)) continue;
        char path[512];
        struct stat st;
        if (!storage_path(path, root, entry->d_name) || lstat(path, &st) || !S_ISDIR(st.st_mode)) {
            usage->incomplete = true;
            continue;
        }
        if (storage_same_path(path, source) || storage_same_path(path, imported)) continue;
        if (!storage_tree(watch, path, 64, usage, false)) usage->incomplete = true;
    }
    if (closedir(dir)) usage->incomplete = true;
}

void iz_storage_measure(const char *self, uint64_t title, bool switch1, const char *source,
                        const char *imported, IzStorageReport *report, bool (*stop)(void *), void *context) {
    const StorageWatch control = {stop, context}, *watch = &control;
    *report = (IzStorageReport){0};
    struct statvfs space;
    if (!statvfs("sdmc:/", &space)) {
        uint64_t block = space.f_frsize ? space.f_frsize : space.f_bsize;
        if (block && space.f_bavail <= UINT64_MAX / block) {
            report->available = space.f_bavail * block;
            report->free_known = true;
        }
    }
    char id[17], roots[IZ_HISTORY_ROOTS][IZ_HISTORY_PATH];
    size_t count;
    snprintf(id, sizeof id, "%016llx", (unsigned long long)(title & ~UINT64_C(0xfff)));
    source_usage(watch, source, &report->groups[IZ_STORAGE_SOURCE]);
    if (imported && *imported && !storage_same_path(imported, source))
        report->groups[IZ_STORAGE_IMPORT].incomplete = !storage_tree(watch, imported, 64, &report->groups[IZ_STORAGE_IMPORT], false);
    prepared_sizes(watch, id, switch1, source, imported, &report->groups[IZ_STORAGE_PREPARED]);
    add_usage(watch, &report->groups[IZ_STORAGE_EXPORTS], "sdmc:/BreRun/exports", id);
    if (stopping(watch) || !iz_save_history_roots(self, title, switch1, roots, &count)) {
        for (size_t j = IZ_STORAGE_MODS; j <= IZ_STORAGE_BACKUPS; ++j) report->groups[j].incomplete = true;
        report->groups[IZ_STORAGE_CACHE].incomplete = true;
        return;
    }
    for (size_t r = 0; r < count; ++r) {
        add_usage(watch, &report->groups[IZ_STORAGE_MODS], roots[r], "mods");
        add_usage(watch, &report->groups[IZ_STORAGE_MODS], roots[r], "downloads");
        add_usage(watch, &report->groups[IZ_STORAGE_MODS], roots[r], "romfs");
        add_usage(watch, &report->groups[IZ_STORAGE_CACHE], roots[r], "cache");
        add_usage(watch, &report->groups[IZ_STORAGE_LIVE], roots[r], "saves");
        add_usage(watch, &report->groups[IZ_STORAGE_BACKUPS], roots[r], "backups");
    }
}

void iz_storage_inspect(const char *self, uint64_t title, bool switch1, const char *source,
                        const char *imported, IzStorageReport *report) {
    iz_storage_measure(self, title, switch1, source, imported, report, NULL, NULL);
}
