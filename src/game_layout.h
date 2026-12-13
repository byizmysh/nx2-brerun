// SPDX-License-Identifier: GPL-2.0-only
#ifndef IZ_GAME_LAYOUT_H
#define IZ_GAME_LAYOUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>
#include <dirent.h>

#define IZ_GAME_SAVE_SUFFIX "/saves/direct"
#define IZ_GAME_MODS "mods"
#define IZ_GAME_DOWNLOADS "downloads"
#define IZ_GAME_PROFILES "profiles"
#define IZ_LAYOUT_PENDING ".brerun-data-layout-pending"

static inline bool iz_game_layout_ready(const char *data) {
    char path[1024];
    struct stat st;
    if (!data || !*data || strlen(data) + 40 >= sizeof path) return false;
    const char *end = strrchr(data, '/');
    if (end) {
        snprintf(path, sizeof path, "%.*s/" IZ_LAYOUT_PENDING, (int)(end - data), data);
        if (!lstat(path, &st) || errno != ENOENT) return false;
    }
    const char *const old[] = {IZ_LAYOUT_PENDING, "save", "save-lfs", "modsets", "modsets.inbox", "modsets.enabled", "modsets.profiles"};
    for (size_t i = 0; i < sizeof old / sizeof *old + 9; ++i) {
        int n = i < sizeof old / sizeof *old ? snprintf(path, sizeof path, "%s/%s", data, old[i]) :
            snprintf(path, sizeof path, "%s/save-lfs-%u", data, (unsigned)(i - sizeof old / sizeof *old + 1));
        if (n < 0 || (size_t)n >= sizeof path || !lstat(path, &st) || errno != ENOENT) return false;
    }
    return true;
}

/* Layout 193 has one path for each kind of data. No old-layout fallback. */
static inline bool iz_game_layout_prepare(const char *data) {
    char path[1024];
    struct stat st;
    if (!data || !*data || strlen(data) + 32 >= sizeof path || !iz_game_layout_ready(data)) return false;
    const char *const dirs[] = {"", "saves", "saves/direct", "backups", "mods", "downloads", "profiles"};
    for (size_t i = 0; i < sizeof dirs / sizeof *dirs; ++i) {
        snprintf(path, sizeof path, "%s%s%s", data, *dirs[i] ? "/" : "", dirs[i]);
        if ((mkdir(path, 0777) && errno != EEXIST) || lstat(path, &st) || !S_ISDIR(st.st_mode)) return false;
    }
    return true;
}

static inline unsigned iz_game_slot_number(const char *leaf) {
    return leaf && strlen(leaf) == 6 && !memcmp(leaf, "slot-", 5) && leaf[5] >= '1' && leaf[5] <= '9'
        ? (unsigned)(leaf[5] - '0') : 0;
}

/* Shared data belongs to a native LayeredFS slot, its snapshot or its
 * unpublished restore tree. Direct slots and Switch 1 stay account-only. */
static inline bool iz_device_save_tree(const char *path) {
    for (const char *p = path; p && *p; ) {
        if (!strncmp(p, "contents/04", 11) && strspn(p + 9, "0123456789abcdefABCDEF") == 16) {
            const char *suffix = p + 25;
            if (!strncmp(suffix, "/saves/", 7)) return iz_game_slot_number(suffix + 7) != 0;
            if (!strncmp(suffix, "/backups/slot-", 14))
                return suffix[14] >= '1' && suffix[14] <= '9' && suffix[15] == '/';
            if (!strncmp(suffix, "/.restore-", 10)) {
                const char *leaf = strchr(suffix + 10, '/');
                return leaf && (!strcmp(leaf, "/tmp") || !strcmp(leaf, "/ready"));
            }
        }
        p = strchr(p, '/');
        if (p) ++p;
    }
    return false;
}

static inline bool iz_direct_slot_path(const char *data, unsigned slot, char *out, size_t capacity) {
    if (!data || !*data || slot < 1 || slot > 9) return false;
    int n = snprintf(out, capacity, "%s/saves/direct/slot-%u", data, slot);
    return n > 0 && (size_t)n < capacity;
}

/* Only numbered slots are supported. Flat saves are migrated by the installer,
 * never treated as an empty slot or silently read through the old path. */
static inline bool iz_direct_slots_ready(const char *data) {
    char root[1024], path[1056];
    if (!data || !*data) return false;
    int n = snprintf(root, sizeof root, "%s/saves/direct", data);
    if (n < 0 || (size_t)n >= sizeof root) return false;
    struct stat st;
    if (lstat(root, &st)) return errno == ENOENT;
    if (!S_ISDIR(st.st_mode)) return false;
    DIR *dir = opendir(root);
    if (!dir) return false;
    bool ok = true;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) { if (errno) ok = false; break; }
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        if (!iz_game_slot_number(entry->d_name)) { ok = false; break; }
        snprintf(path, sizeof path, "%s/%.6s", root, entry->d_name);
        if (lstat(path, &st) || !S_ISDIR(st.st_mode)) { ok = false; break; }
    }
    if (closedir(dir)) ok = false;
    return ok;
}

static inline bool iz_game_slot_path(const char *data, unsigned slot, char *out, size_t capacity) {
    if (!data || !*data || slot < 1 || slot > 9) return false;
    int n = snprintf(out, capacity, "%s/saves/slot-%u", data, slot);
    return n > 0 && (size_t)n < capacity;
}

/* Snapshot paths are derived only from an exact saves/slot-N path. */
static inline bool iz_game_slot_backups(const char *slot, char *out, size_t capacity) {
    const char *leaf = slot ? strrchr(slot, '/') : NULL;
    if (!leaf || !iz_game_slot_number(leaf + 1) || leaf - slot < 6 || memcmp(leaf - 6, "/saves", 6)) return false;
    int n = snprintf(out, capacity, "%.*s/backups/%s", (int)(leaf - slot - 6), slot, leaf + 1);
    return n > 0 && (size_t)n < capacity;
}

static inline bool iz_game_backup_slot(const char *folder, char *out, size_t capacity) {
    const char *leaf = folder ? strrchr(folder, '/') : NULL;
    if (!leaf || !iz_game_slot_number(leaf + 1) || leaf - folder < 8 || memcmp(leaf - 8, "/backups", 8)) return false;
    int n = snprintf(out, capacity, "%.*s/saves/%s", (int)(leaf - folder - 8), folder, leaf + 1);
    return n > 0 && (size_t)n < capacity;
}
#endif
