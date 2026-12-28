// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "shortcut_catalog.h"
#include "cover.h"
#include <stdatomic.h>

typedef struct {
    IzShortcut game;
    uint64_t art;
    size_t index;
} BrHbCard;
typedef bool (*BrHbArtwork)(void *, size_t, Cover *);
typedef struct { size_t published, unchanged, removed, skipped, errors; } BrHbResult;

bool br_hb_read(const char *id, IzShortcut *entry);
bool br_hb_pending(void);
BrHbResult br_hb_sync(BrHbCard *cards, size_t count, bool enable, bool prune, bool verify,
                      BrHbArtwork artwork, void *ctx, const atomic_bool *cancel);
