#include "install_layout.h"
#include "storage.h"
#include "layered/bridge.h"
#include "nup_parts.h"
#include "save_history.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

static bool storage_path(char out[512], const char *root, const char *leaf) {
    if (!root || !*root || !leaf || !*leaf || !strcmp(leaf, ".") || !strcmp(leaf, "..") || strpbrk(leaf, "/\\:"))
        return false;
    const int n = snprintf(out, 512, "%s/%s", root, leaf);
    return n > 0 && n < 512;
}

static bool storage_tree(const char *path, unsigned left, IzStorageUsage *usage, bool optional) {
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
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) { if (errno) ok = false; break; }
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        char child[512];
        if (!storage_path(child, path, entry->d_name) || !storage_tree(child, left - 1, usage, false)) ok = false;
    }
    return !closedir(dir) && ok;
}

static void add_usage(IzStorageUsage *usage, const char *root, const char *leaf) {
    char path[512];
    if (!storage_path(path, root, leaf) || !storage_tree(path, 64, usage, true)) usage->incomplete = true;
}

static void source_usage(const char *source, IzStorageUsage *usage) {
    if (!source || !*source) { usage->incomplete = true; return; }
    NupPartName layout;
    if (!nup_part_start(source, &layout)) {
        usage->incomplete = !storage_tree(source, 64, usage, false);
        return;
    }
    bool gap = false;
    unsigned parts = layout.limit - layout.first;
    if (parts > NUP_PART_LIMIT) parts = NUP_PART_LIMIT;
    for (unsigned i = 0; i < parts; ++i) {
        char part[512];
        struct stat st;
        if (!nup_part_path(source, &layout, i, part, sizeof part)) { usage->incomplete = true; break; }
        if (lstat(part, &st)) {
            if (errno != ENOENT || !i) usage->incomplete = true;
            gap = true;
            continue;
        }
        if (gap || !S_ISREG(st.st_mode)) usage->incomplete = true;
        if (!storage_tree(part, 64, usage, false)) usage->incomplete = true;
    }
}

static void prepared_sizes(const char *id, bool switch1, IzStorageUsage *usage) {
    if (!switch1) { add_usage(usage, IZ_SHARED_DATA "/games", id); return; }
    DIR *dir = opendir(IZ_SWITCH_STAGE_ROOT);
    if (!dir) { if (errno != ENOENT) usage->incomplete = true; return; }
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) { if (errno) usage->incomplete = true; break; }
        const char *n = entry->d_name;
        if (strlen(n) == 33 && !strncmp(n, id, 16) && n[16] == '-' &&
            strspn(n+17, "0123456789abcdef") == 16) add_usage(usage, IZ_SWITCH_STAGE_ROOT, n);
    }
    if (closedir(dir)) usage->incomplete = true;
}

void iz_storage_inspect(const char *self, uint64_t title, bool switch1, const char *source,
                        const char *imported, IzStorageReport *report) {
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
    source_usage(source, &report->groups[IZ_STORAGE_SOURCE]);
    if (imported && *imported && (!source || strcmp(imported, source)))
        report->groups[IZ_STORAGE_IMPORT].incomplete = !storage_tree(imported, 64, &report->groups[IZ_STORAGE_IMPORT], false);
    prepared_sizes(id, switch1, &report->groups[IZ_STORAGE_PREPARED]);
    add_usage(&report->groups[IZ_STORAGE_EXPORTS], "sdmc:/BreRun/exports", id);
    if (!iz_save_history_roots(self, title, switch1, roots, &count)) {
        for (size_t j = IZ_STORAGE_MODS; j <= IZ_STORAGE_BACKUPS; ++j) report->groups[j].incomplete = true;
        return;
    }
    for (size_t r = 0; r < count; ++r) {
        add_usage(&report->groups[IZ_STORAGE_MODS], roots[r], "modsets");
        add_usage(&report->groups[IZ_STORAGE_MODS], roots[r], "mods");
        add_usage(&report->groups[IZ_STORAGE_LIVE], roots[r], "save");
        add_usage(&report->groups[IZ_STORAGE_BACKUPS], roots[r], "backups");
        for (unsigned s = 0; s <= 9; ++s) {
            char slot[32], backup[42];
            if (s) snprintf(slot, sizeof slot, "save-lfs-%u", s);
            else strcpy(slot, "save-lfs");
            snprintf(backup, sizeof backup, "%s.backups", slot);
            add_usage(&report->groups[IZ_STORAGE_LIVE], roots[r], slot);
            add_usage(&report->groups[IZ_STORAGE_BACKUPS], roots[r], backup);
        }
    }
}
