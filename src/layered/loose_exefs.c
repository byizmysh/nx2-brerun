// SPDX-License-Identifier: GPL-2.0-or-later
#include "loose_exefs.h"
#include "prepared_state.h"
#include "../boot.h"
#include "../library_cache.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __SWITCH__
#include <switch.h>
#endif

bool iz_loose_game_dir(const char *home, uint64_t title) {
    char path[288];
    if (!home || title >> 56 != 4 || (title & 4095) || strnlen(home, 256) >= 256 ||
        strncmp(home, "sdmc:/", 6) || !iz_library_game_path(home + 6)) return false;
    snprintf(path, sizeof path, "%s/exefs", home);
    struct stat st;
    for (char *end = path + 6; ; ++end) {
        if (*end && *end != '/') continue;
        const char saved = *end;
        *end = 0;
        if (lstat(path, &st) || !S_ISDIR(st.st_mode)) return false;
        if (!saved) break;
        *end = saved;
    }
    return iz_probe_exefs_title(home) == title;
}

// An I/O error, a link or an unexpected file type must never be treated as
// permission to supply an absent module's empty placeholder.
static int file_state(const char *path, bool empty) {
    struct stat st;
    if (lstat(path, &st)) return errno == ENOENT ? 0 : -1;
    return S_ISREG(st.st_mode) && (empty ? st.st_size == 0 : st.st_size > 0) ? 1 : -1;
}

static int missing_slots(const char *home) {
    char path[320];
    int missing = 0;
    bool ended = false;
    for (int i = 0; i < 10; ++i) {
        int n = snprintf(path, sizeof path, "%s/exefs/subsdk%d", home, i);
        const int module = file_state(path, false);
        strcpy(path + n, ".stub");
        const int stub = file_state(path, true);
        strcpy(path + n, ".stub.nx2");
        if (module < 0 || stub < 0 || file_state(path, true) != 0 ||
            (module && (stub || ended))) return -1;
        if (!module) {
            ended = true;
            if (!stub) missing |= 1 << i;
        }
    }
    return missing;
}

int iz_loose_subsdk(const char *home, uint64_t title, bool launch) {
    if (!home || title >> 56 != 4 || strncmp(home, "sdmc:/", 6)) return 0;
    if (strnlen(home, 256) >= 256) return -1;
    // Leave prepared games and other formats under their own inventory rules.
    static const char *const managed[] = {
        "info.txt", "exefs.nsp", IZ_PREPARE_INTENT_NAME, IZ_PREPARE_READY_NAME,
        IZ_PREPARE_READY_TEMP_NAME, IZ_PREPARE_EXEFS_INVENTORY_NAME,
        IZ_PREPARE_EXEFS_CONTENT_NAME, IZ_PREPARE_DAMAGED_NAME
    };
    char path[320];
    struct stat st;
    for (unsigned i = 0; i < sizeof managed / sizeof *managed; ++i) {
        snprintf(path, sizeof path, "%s/%s", home, managed[i]);
        if (!lstat(path, &st)) return 0;
        if (errno != ENOENT) return -1;
    }
    if (!iz_loose_game_dir(home, title)) return -1;
    snprintf(path, sizeof path, "%s/exefs/main", home);
    if (file_state(path, false) != 1) return -1;
    snprintf(path, sizeof path, "%s/exefs/main.npdm", home);
    if (file_state(path, false) != 1) return -1;
    const int mask = missing_slots(home);
    if (mask <= 0) return mask;
    int count = 0;
    for (int i = 0; i < 10; ++i) {
        if (!(mask & (1 << i))) continue;
        ++count;
        if (!launch) continue;
        // Same empty markers as the extractor. Every successful prefix is
        // valid and retryable. Never replace or delete an existing file.
        snprintf(path, sizeof path, "%s/exefs/subsdk%d.stub", home, i);
        const int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
        if (fd < 0) return -1;
        const bool synced = fsync(fd) == 0;
        if (close(fd) || !synced) return -1;
    }
    if (launch) {
#ifdef __SWITCH__
        if (R_FAILED(fsdevCommitDevice("sdmc"))) return -1;
#endif
        if (!iz_loose_game_dir(home, title) || missing_slots(home) != 0) return -1;
    }
    return count;
}
