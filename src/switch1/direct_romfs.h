// SPDX-License-Identifier: MIT
#pragma once
#include "romfs_inventory.h"
#include <stdio.h>

// New imports use a single file or a directory of numbered parts. Legacy
// sibling parts stay readable. Never rename a shared LayeredFS import.
// Both the menu and the embedded reader must agree on the first path and
// the total size so a partial part enumeration cannot open just part 00.
static bool br_direct_romfs(const char *root, char *path, size_t room,
                            uint64_t *expected, bool *directory) {
    int n = snprintf(path, room, "%s/romfs.bin", root);
    if (n < 0 || (size_t)n + sizeof ".00" > room) return false;
    struct stat st;
    *directory = false;
    *expected = 0;
    unsigned count;
    if (!br_romfs_inventory(root, path, &st, &count)) return false;
    if (!count) {
        *directory = S_ISDIR(st.st_mode);
        if (!*directory) { *expected = (uint64_t)st.st_size; return true; }
        if (!br_romfs_part_count(path, true, &count)) return false;
    }
    uint64_t width = 0;
    for (unsigned i = 0; i < count; ++i) {
        snprintf(path+n, room-n, *directory ? "/%02u" : ".%02u", i);
        if (lstat(path, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0) return false;
        const uint64_t bytes = (uint64_t)st.st_size;
        if (!i) width = bytes;
        if (bytes > width || (i + 1 < count && bytes != width) || bytes > UINT64_MAX - *expected) return false;
        *expected += bytes;
    }
    if (*directory) path[n] = 0;
    else memcpy(path+n, ".00", 4);
    return true;
}
