// SPDX-License-Identifier: MIT
#pragma once
#include <dirent.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

// Check all names before using any part. A size match alone cannot rule out
// stale tails or a second layout left by another copy operation.
static inline bool br_romfs_part_count(const char *folder, bool nested, unsigned *count) {
    DIR *dir = opendir(folder);
    if (!dir) return false;
    bool ok = true;
    uint64_t seen = 0;
    unsigned n = 0;
    while (ok) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) { ok = !errno; break; }
        const char *s = entry->d_name;
        if (!strcmp(s, ".") || !strcmp(s, "..")) continue;
        if (!nested) {
            if (strncasecmp(s, "romfs.bin.", 10)) continue;
            s += 10;
            if (*s < '0' || *s > '9') continue;
        }
        if (strlen(s) != 2 || strspn(s, "0123456789") != 2) { ok = false; break; }
        unsigned i = (s[0] - '0') * 10 + (s[1] - '0');
        if (i >= (nested ? 64u : 16u) || (seen & (UINT64_C(1) << i))) { ok = false; break; }
        seen |= UINT64_C(1) << i;
        ++n;
    }
    if (closedir(dir) || !ok || (seen & (seen + 1))) return false;
    *count = n;
    return !nested || n;
}

// Sibling parts are only valid if romfs.bin is known to be absent.
// A zero count on success means that image contains the whole file or folder.
static inline bool br_romfs_inventory(const char *root, const char *path, struct stat *image,
                                      unsigned *siblings) {
    if (!br_romfs_part_count(root, false, siblings)) return false;
    if (lstat(path, image)) return errno == ENOENT && *siblings >= 2;
    return !*siblings && (S_ISDIR(image->st_mode) || (S_ISREG(image->st_mode) && image->st_size > 0));
}
