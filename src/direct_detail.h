// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define BR_DETAIL_NAME ".brerun-next-direct"
#define BR_DETAIL_BODY "BreRun Direct startup report 1\n"

// A foreign, corrupt or inaccessible file must never arm diagnostics or be removed.
static inline int br_detail_state(const char *path) {
    if (!path || !*path) return -1;
    struct stat st;
    if (lstat(path, &st)) return errno == ENOENT ? 0 : -1;
    if (!S_ISREG(st.st_mode) || st.st_size != sizeof(BR_DETAIL_BODY)-1) return -1;
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    char data[sizeof BR_DETAIL_BODY];
    bool exact = fread(data,1,sizeof data,f)==sizeof data-1 && !ferror(f) && feof(f) &&
                 !memcmp(data, BR_DETAIL_BODY, sizeof data-1);
    return !fclose(f) && exact ? 1 : -1;
}

static inline bool br_detail_consume(const char *path) {
    return br_detail_state(path)==1 && !unlink(path);
}

static inline bool br_detail_arm(const char *path) {
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) return false;
    bool ok = write(fd, BR_DETAIL_BODY, sizeof BR_DETAIL_BODY-1)==sizeof BR_DETAIL_BODY-1 && !fsync(fd);
    if (close(fd)) ok=false;
    if (!ok) { unlink(path); return false; }
    return br_detail_state(path)==1;
}
