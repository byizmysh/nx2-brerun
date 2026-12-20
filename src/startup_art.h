// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "cover.h"

bool br_read_startup_art(Cover *, const char *);

typedef struct {
    Cover image;
    uint64_t until;
} BrStartupArt;

static inline bool br_art_allowed(bool shortcut, bool dialog, bool restoring) {
    return !shortcut && !dialog && !restoring;
}

// The input that dismisses the picture must not also open the highlighted game.
static inline bool br_advance_art(BrStartupArt *art, uint64_t now, bool input, bool dialog) {
    if (!art->image.pixels) return false;
    if (!art->until) art->until = now + UINT64_C(900000000);
    if (!input && !dialog && now < art->until) return false;
    cover_clear(&art->image);
    return true;
}
