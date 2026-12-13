// SPDX-License-Identifier: GPL-2.0-only
#ifndef IZ_LAYERED_SAVE_SLOT_H
#define IZ_LAYERED_SAVE_SLOT_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "../game_layout.h"

typedef enum { IZ_SLOT_UNAVAILABLE, IZ_SLOT_NEW, IZ_SLOT_PRESENT } IzLayeredSlotPath;

#ifdef __cplusplus
extern "C" {
#endif

/* Find a slot within the already selected game directory. A missing slot
 * gets the numbered path for creation. An unreadable path cannot be used. */
IzLayeredSlotPath iz_layered_slot_path(const char *data, unsigned slot, char *out, size_t capacity);
unsigned iz_layered_initial_slot(const char *app, uint64_t title, const char *data, unsigned slot, unsigned own);

#ifdef __cplusplus
}
#endif

static inline unsigned iz_layered_slot_number(const char *leaf) {
    return iz_game_slot_number(leaf);
}

#endif
