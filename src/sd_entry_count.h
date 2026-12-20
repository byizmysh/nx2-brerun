// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <dirent.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef __SWITCH__
#include <switch/runtime/devices/fs_dev.h>
#endif

#ifndef __SWITCH__
static inline int br_sd_real_entry(const struct dirent *entry) {
    return strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..");
}
#endif

/* The console's filesystem service reports the count independently of the
 * C directory iterator. A silently shortened listing must not be treated as complete. */
static inline bool br_sd_entry_count(const char *path, uint64_t *count) {
#ifdef __SWITCH__
    FsFileSystem *sd = fsdevGetDeviceFileSystem("sdmc");
    FsDir dir;
    if (!sd || strncmp(path, "sdmc:/", 6) ||
        R_FAILED(fsFsOpenDirectory(sd, path + 5, FsDirOpenMode_ReadDirs | FsDirOpenMode_ReadFiles, &dir)))
        return false;
    s64 total = -1;
    Result rc = fsDirGetEntryCount(&dir, &total);
    fsDirClose(&dir);
    if (R_FAILED(rc) || total < 0) return false;
    *count = (uint64_t)total;
#else
    struct dirent **items = NULL;
    int total = scandir(path, &items, br_sd_real_entry, NULL);
    if (total < 0) return false;
    for (int i = 0; i < total; ++i) free(items[i]);
    free(items);
    *count = (uint64_t)total;
#endif
    return true;
}
