// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <dirent.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

// The provider accepts at most 128 distinct images. Only a sorted list of the
// current game's indices is passed to the optional kaiHEN AOC1 provider.
typedef struct IzAddonCatalog {
    char path[448];
    uint16_t ids[128];
    uint32_t count;
} IzAddonCatalog;

static inline bool iz_addon_image(const char *file) {
    struct stat st;
    if (lstat(file, &st) || !S_ISREG(st.st_mode) || st.st_size < 0x200) return false;
    FILE *f = fopen(file, "rb");
    if (!f) return false;
    uint64_t header[10];
    bool ok = fread(header, 1, sizeof header, f) == sizeof header && !ferror(f);
    if (fclose(f) || !ok || header[0] != sizeof header || header[9] != 0x200) return false;
    uint64_t end = header[9];
    for (unsigned i = 1; i < 9; i += 2) {
        uint64_t offset = header[i], size = header[i+1];
        if (offset < end || offset > (uint64_t)st.st_size || !size || size > (uint64_t)st.st_size - offset)
            return false;
        end = offset + size;
    }
    return end == (uint64_t)st.st_size;
}

static inline bool iz_addon_catalog(const char *home, uint64_t title, IzAddonCatalog *catalog) {
    memset(catalog, 0, sizeof *catalog);
    if (!home || strncmp(home, "sdmc:/", 6) || !title) return false;
    char root[512], file[560];
    int n = snprintf(root, sizeof root, "%s/aoc", home);
    if (n <= 5 || n >= (int)sizeof root) return false;
    struct stat st;
    if (lstat(root, &st)) return errno == ENOENT;
    if (!S_ISDIR(st.st_mode) || (size_t)n - 5 >= sizeof catalog->path) return false;
    memcpy(catalog->path, root + 5, n - 4);
    DIR *dir = opendir(root);
    if (!dir) return false;
    bool ok = true;
    const uint64_t base = (title & ~UINT64_C(0xfff)) + 0x1000;
    while (ok) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) { ok = !errno; break; }
        const char *leaf = entry->d_name;
        if (strlen(leaf) != 16 || strspn(leaf, "0123456789ABCDEFabcdef") != 16) continue;
        uint64_t id = strtoull(leaf, NULL, 16);
        if ((id & ~UINT64_C(0xfff)) != base || !(id & 0xfff)) continue;
        uint16_t index = id & 0xfff;
        n = snprintf(file, sizeof file, "%s/%s", root, leaf);
        if (n < 0 || (size_t)n + sizeof "/romfs.bin" > sizeof file || lstat(file, &st) ||
            !S_ISDIR(st.st_mode) || catalog->count == 128) { ok = false; break; }
        memcpy(file + n, "/romfs.bin", sizeof "/romfs.bin");
        if (!iz_addon_image(file)) { ok = false; break; }
        unsigned j = catalog->count;
        while (j && catalog->ids[j-1] > index) { catalog->ids[j] = catalog->ids[j-1]; j--; }
        if (j && catalog->ids[j-1] == index) { ok = false; break; }
        catalog->ids[j] = index;
        catalog->count++;
    }
    return !closedir(dir) && ok;
}

// Populate the documented provider record in the verified session copy.
static inline bool iz_addon_configure(uint8_t *data, size_t size, uint64_t title, const IzAddonCatalog *catalog) {
    enum { field_size = 0x210 + 2 * 1024 };
    if (!catalog || !catalog->count || catalog->count > 128 || catalog->path[0] != '/' ||
        !memchr(catalog->path, 0, sizeof catalog->path)) return false;
    uint8_t *out = NULL;
    for (size_t pos = 0; pos + 16 + field_size <= size; pos++) {
        if (memcmp(data + pos, "NX2STANDIN-AOC1", 16)) continue;
        if (out) return false;
        out = data + pos + 16;
    }
    if (!out) return false;
    memset(out, 0, field_size);
    memcpy(out, catalog->path, strlen(catalog->path));
    memcpy(out + 0x200, &title, sizeof title);
    memcpy(out + 0x208, &catalog->count, sizeof catalog->count);
    memcpy(out + 0x210, catalog->ids, catalog->count * sizeof catalog->ids[0]);
    return true;
}
