// SPDX-License-Identifier: GPL-2.0-only
#include "save_slot.h"
#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>

IzLayeredSlotPath iz_layered_slot_path(const char *data, unsigned slot, char *out, size_t capacity) {
    if (!iz_game_slot_path(data, slot, out, capacity)) return IZ_SLOT_UNAVAILABLE;
    struct stat status;
    if (!lstat(out, &status)) return S_ISDIR(status.st_mode) ? IZ_SLOT_PRESENT : IZ_SLOT_UNAVAILABLE;
    return errno == ENOENT ? IZ_SLOT_NEW : IZ_SLOT_UNAVAILABLE;
}
