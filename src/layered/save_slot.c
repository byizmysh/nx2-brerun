// SPDX-License-Identifier: GPL-2.0-only
#include "save_slot.h"
#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>

IzLayeredSlotPath iz_layered_slot_path(const char *data, unsigned slot, char *out, size_t capacity) {
    if (!data || !*data || slot < 1 || slot > 9) return IZ_SLOT_UNAVAILABLE;
    const int n = snprintf(out, capacity, "%s/save-lfs-%u", data, slot);
    if (n < 0 || (size_t)n >= capacity) return IZ_SLOT_UNAVAILABLE;
    struct stat status;
    if (!lstat(out, &status)) return S_ISDIR(status.st_mode) ? IZ_SLOT_PRESENT : IZ_SLOT_UNAVAILABLE;
    if (errno != ENOENT) return IZ_SLOT_UNAVAILABLE;
    if (slot != 1) return IZ_SLOT_NEW;
    // Older builds stored slot 1 without its number. Only absence of the
    // preferred directory allows the alias. A new slot gets the numbered name.
    out[n - 2] = 0;
    if (!lstat(out, &status)) return S_ISDIR(status.st_mode) ? IZ_SLOT_PRESENT : IZ_SLOT_UNAVAILABLE;
    if (errno != ENOENT) return IZ_SLOT_UNAVAILABLE;
    memcpy(out + n - 2, "-1", 3);
    return IZ_SLOT_NEW;
}
