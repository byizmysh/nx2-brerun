// SPDX-License-Identifier: MIT
#pragma once
#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>

// Never treat a failed media read as permission to replace a file.
static int br_patch_exists(const char *path) {
    struct stat st;
    if (!stat(path, &st)) return S_ISREG(st.st_mode) ? 1 : -1;
    return errno == ENOENT ? 0 : -1;
}

static int br_patch_move(const char *from, const char *to, int on) {
    char backup[680];
    if (br_patch_exists(from) != 1) return -1;
    int present = br_patch_exists(to);
    if (present < 0 || (present && on)) return -1;
    if (present) {
        for (unsigned i = 1; ; ++i) {
            if (i > 99) return -1;
            int n = i == 1 ? snprintf(backup, sizeof backup, "%s.prev", to)
                           : snprintf(backup, sizeof backup, "%s.prev%u", to, i);
            if (n < 0 || (size_t)n >= sizeof backup) return -1;
            int taken = br_patch_exists(backup);
            if (taken < 0) return -1;
            if (!taken) break;
        }
        if (rename(to, backup)) return -1;
    }
    if (!rename(from, to)) return 0;
    // A disconnected card can also prevent rollback. Keep the backup then.
    if (present && br_patch_exists(to) == 0) (void)rename(backup, to);
    return -1;
}

static int switch_files(const Nx2Patch *p, int on) {
    char dir[400], from[660], to[664];
    folder_of(p, dir, sizeof dir);
    for (unsigned moved = 0; moved <= 64; ++moved) {
        DIR *d = opendir(dir);
        if (!d) return -1;
        int found = 0;
        for (;;) {
            errno = 0;
            struct dirent *e = readdir(d);
            if (!e) { if (errno) found = -1; break; }
            if (patch_file(e->d_name) != (on ? 2 : 1)) continue;
            const size_t len = strlen(e->d_name);
            if (len <= 4 || len > 255) { found = -1; break; }
            int a = snprintf(from, sizeof from, "%s/%s", dir, e->d_name);
            int b = on ? snprintf(to, sizeof to, "%s/%.*s", dir, (int)len - 4, e->d_name)
                       : snprintf(to, sizeof to, "%s/%s.off", dir, e->d_name);
            if (a < 0 || b < 0 || (size_t)a >= sizeof from || (size_t)b >= sizeof to) {
                found = -1;
                break;
            }
            if (on && br_patch_exists(to) == 1) continue;
            found = 1;
            break;
        }
        if (closedir(d) || found < 0) return -1;
        if (!found) return 0;
        if (moved == 64 || br_patch_move(from, to, on)) return -1;
    }
    return -1;
}
