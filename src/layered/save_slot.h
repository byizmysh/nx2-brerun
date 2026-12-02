// SPDX-License-Identifier: GPL-2.0-only
#ifndef IZ_LAYERED_SAVE_SLOT_H
#define IZ_LAYERED_SAVE_SLOT_H

#include <stddef.h>
#include <string.h>

typedef enum { IZ_SLOT_UNAVAILABLE, IZ_SLOT_NEW, IZ_SLOT_PRESENT } IzLayeredSlotPath;

#ifdef __cplusplus
extern "C" {
#endif

/* Find a slot within the already selected game directory. A missing slot
 * gets the numbered path for creation. An unreadable path cannot be used. */
IzLayeredSlotPath iz_layered_slot_path(const char *data, unsigned slot, char *out, size_t capacity);

#ifdef __cplusplus
}
#endif

static inline unsigned iz_layered_slot_number(const char *leaf) {
    if (!strcmp(leaf, "save-lfs")) return 1;
    if (strncmp(leaf, "save-lfs-", 9) || leaf[9] < '1' || leaf[9] > '9' || leaf[10]) return 0;
    return (unsigned)(leaf[9] - '0');
}

#endif
