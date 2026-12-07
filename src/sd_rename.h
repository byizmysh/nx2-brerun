#pragma once

#include <stdbool.h>
#include <stdio.h>
#ifdef __SWITCH__
#include <string.h>
#include <switch.h>
#else
#include <fcntl.h>
#endif

/* Preserve an occupied destination, including an empty directory. */
static inline bool iz_sd_rename_no_replace(const char *from, const char *to, bool directory) {
#ifdef __SWITCH__
    FsFileSystem *sd = fsdevGetDeviceFileSystem("sdmc");
    if (!sd || strncmp(from, "sdmc:/", 6) || strncmp(to, "sdmc:/", 6)) return false;
    return R_SUCCEEDED(directory ? fsFsRenameDirectory(sd, from + 5, to + 5) : fsFsRenameFile(sd, from + 5, to + 5));
#elif defined(__linux__)
    (void)directory;
    return !renameat2(AT_FDCWD, from, AT_FDCWD, to, RENAME_NOREPLACE);
#elif defined(__APPLE__)
    (void)directory;
    return !renamex_np(from, to, RENAME_EXCL);
#else
    (void)from;
    (void)to;
    (void)directory;
    return false;
#endif
}
