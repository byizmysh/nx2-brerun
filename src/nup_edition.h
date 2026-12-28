// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "nup_identity.h"
#include <stddef.h>

// A program index alone does not link two titles. Accept an indexed pair
// only if the native program's control data identifies program 1 and names
// the matching application as save owner. Ownership is evidence of a pair,
// never an instruction to redirect saves or to change the selected Title ID.
typedef struct {
    uint64_t companion, meta_at;
    uint32_t meta_size, bases;
} BrNupEdition;

static inline bool br_nup_record(BrNupIdentity *game, BrNupEdition *pair, uint64_t id,
                                 uint64_t meta_at, uint32_t meta_size) {
    ++pair->bases;
    if (game->indexed) return false;
    if ((id >> 56) == 4 && (id & 0xfff) == 1) {
        pair->meta_at = meta_at;
        pair->meta_size = meta_size;
    }
    if (br_nup_base(game, id)) return true;
    if (pair->bases != 2) return false;
    uint64_t p0 = id & 1 ? game->title : id;
    uint64_t p1 = id & 1 ? id : game->title;
    if ((p0 >> 56 != 1 && p0 >> 56 != 4) || (p0 & 0xfff) ||
        (p1 >> 56) != 4 || (p1 & 0xfff) != 1 ||
        ((p0 ^ p1) & UINT64_C(0x00fffffffffffffe))) return false;
    pair->companion = p0;
    game->title = p1;
    game->indexed = game->mixed = true;
    return true;
}

typedef bool (*BrNupMetaRead)(void *, uint64_t, void *, size_t);
static inline bool br_nup_confirm(const BrNupEdition *pair, uint64_t data_at, uint64_t bytes,
                                  BrNupMetaRead read, void *user) {
    if (!pair->companion) return true;
    uint64_t at = pair->meta_at;
    if (!read || !data_at || at < data_at || at > bytes || pair->meta_size > bytes - at ||
        pair->meta_size > (8u << 20)) return false;
    const uint64_t end = at + pair->meta_size;
    bool found = false;
    for (unsigned i = 0; at < end; ++i) {
        unsigned char header[8];
        if (i >= 128 || end - at < sizeof header || !read(user, at, header, sizeof header)) return false;
        at += sizeof header;
        unsigned kind = header[0] | (unsigned)header[1] << 8;
        uint32_t size = header[4] | (uint32_t)header[5] << 8 |
                        (uint32_t)header[6] << 16 | (uint32_t)header[7] << 24;
        if (size > end - at) return false;
        // NUP fact numbering may start at zero or one.
        if ((kind == 1 || kind == 2) && size > 0x3212 && size <= 0x4000) {
            unsigned char owner[8], index;
            if (found || !read(user, at + 0x3212, &index, 1) || index != 1 ||
                !read(user, at + 0x3078, owner, sizeof owner)) return false;
            uint64_t id = 0;
            for (unsigned j = 0; j < 8; ++j) id |= (uint64_t)owner[j] << (j * 8);
            if (id != pair->companion) return false;
            found = true;
        }
        at += size;
    }
    return found;
}
