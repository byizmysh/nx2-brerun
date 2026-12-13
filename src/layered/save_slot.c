// SPDX-License-Identifier: GPL-2.0-only
#include "save_slot.h"
#include "../save_history.h"
#include "../settings.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>

IzLayeredSlotPath iz_layered_slot_path(const char *data, unsigned slot, char *out, size_t capacity) {
    if (!iz_game_slot_path(data, slot, out, capacity)) return IZ_SLOT_UNAVAILABLE;
    struct stat status;
    if (!lstat(out, &status)) return S_ISDIR(status.st_mode) ? IZ_SLOT_PRESENT : IZ_SLOT_UNAVAILABLE;
    return errno == ENOENT ? IZ_SLOT_NEW : IZ_SLOT_UNAVAILABLE;
}

static bool unused_path(const char *path) {
    struct stat st;
    return lstat(path, &st) && errno == ENOENT;
}

// Older attempts can leave empty user folders and donor audit receipts.
// Never remove them. Any other contents, including an unreadable entry,
// keep the existing slot selected.
static bool empty_slot(const char *path, bool leaf) {
    struct stat st;
    if (lstat(path, &st)) return errno == ENOENT;
    if (!S_ISDIR(st.st_mode)) return false;
    DIR *dir = opendir(path);
    if (!dir) return false;
    bool empty = true;
    while (empty) {
        errno = 0;
        const struct dirent *entry = readdir(dir);
        if (!entry) { empty = !errno; break; }
        const char *name = entry->d_name;
        if (!strcmp(name, ".") || !strcmp(name, "..")) continue;
        if (leaf) { empty = false; break; }
        char child[IZ_HISTORY_PATH];
        const int n = snprintf(child, sizeof child, "%s/%s", path, name);
        if (n < 0 || (size_t)n >= sizeof child) { empty = false; break; }
        if (!strncmp(name, ".brerun-donor-", 14) && strspn(name + 14, "0123456789abcdefABCDEF") == 16 &&
            (!strcmp(name + 30, "-before.tsv") || !strcmp(name + 30, "-after.tsv") ||
             !strcmp(name + 30, "-result.tsv")))
            empty = !lstat(child, &st) && S_ISREG(st.st_mode);
        else if (!strcmp(name, "device") || (strlen(name) == 32 && strspn(name, "0123456789abcdefABCDEF") == 32))
            empty = empty_slot(child, true);
        else empty = false;
    }
    return !closedir(dir) && empty;
}

unsigned iz_layered_initial_slot(const char *app, uint64_t title, const char *data, unsigned slot, unsigned own) {
    if ((title >> 56) != 4 || !slot || slot > 9 || slot != iz_game_direct_slot(app, title)) return slot;
    char roots[IZ_HISTORY_ROOTS][IZ_HISTORY_PATH], path[IZ_HISTORY_PATH], backup[IZ_HISTORY_PATH];
    size_t count = 0;
    if (!iz_save_history_roots(app, title, false, roots, &count) || !count || strcmp(roots[0], data)) return slot;
    for (size_t i = 0; i < count; ++i) {
        if (!iz_game_slot_path(roots[i], slot, path, sizeof path) ||
            !iz_game_slot_backups(path, backup, sizeof backup) || !empty_slot(backup, true) ||
            !empty_slot(path, false)) return slot;
    }
    for (unsigned candidate = 1; candidate <= 9; ++candidate) {
        if (candidate == slot || candidate == own) continue;
        bool free = true;
        for (size_t i = 0; i < count && free; ++i) {
            free = iz_game_slot_path(roots[i], candidate, path, sizeof path) && unused_path(path) &&
                iz_game_slot_backups(path, backup, sizeof backup) && unused_path(backup) &&
                iz_direct_slot_path(roots[i], candidate, path, sizeof path) && unused_path(path);
        }
        if (free) return candidate;
    }
    return slot;
}
