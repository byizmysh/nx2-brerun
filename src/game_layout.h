// SPDX-License-Identifier: GPL-2.0-only
#ifndef IZ_GAME_LAYOUT_H
#define IZ_GAME_LAYOUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>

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
    const char *const dirs[] = {"", "saves", "backups", "mods", "downloads", "profiles"};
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
