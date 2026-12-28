// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdbool.h>
#include <stdint.h>

// Used by the lightweight card reader, Direct and both LayeredFS readers.
// Preserve the program index. Two unrelated bases must never share a slot.
typedef struct {
    uint64_t title;
    bool mixed, update_only, indexed;
} BrNupIdentity;

#define BR_NUP_AMBIGUOUS "This NUP contains unrelated games. Choose an archive for one game."
#define BR_NUP_NO_NATIVE "The native package in this NUP has no matching program."

static inline bool br_nup_base(BrNupIdentity *game, uint64_t id) {
    if (!(id & ~UINT64_C(0xfff)) || id == game->title) return true;
    if (!game->title) {
        game->title = id;
        return true;
    }
    // A cross-generation pair can share a title suffix. Never infer a
    // pairing from package order, a translated name, or a revision number.
    if ((game->title ^ id) != (UINT64_C(5) << 56) ||
        (id >> 56 != 1 && id >> 56 != 4)) return false;
    game->mixed = true;
    if (id >> 56 == 4) game->title = id;
    return true;
}

static inline bool br_nup_before(unsigned a_kind, uint64_t a, uint32_t av,
                                 unsigned b_kind, uint64_t b, uint32_t bv) {
    if (a_kind != b_kind) return a_kind < b_kind;
    if (!a_kind && a != b) return a < b;
    return av < bv;
}

// Process updates only after all bases. Standalone update archives must
// have one owner too. No package is adopted on the strength of its index.
static inline bool br_nup_update_owner(BrNupIdentity *game, uint64_t id) {
    const uint64_t mask = ~UINT64_C(0xfff);
    if (!(id & mask)) return true;
    if (!game->title) {
        game->title = id & mask;
        game->update_only = true;
    }
    return !game->update_only || game->title == (id & mask);
}

static inline bool br_nup_update(const BrNupIdentity *game, uint64_t id) {
    if (game->indexed && (id & 0x7ff) != 1) return false;
    return ((game->title ^ id) & ~UINT64_C(0xfff)) == 0;
}

static inline bool br_nup_executable(const BrNupIdentity *game, uint64_t id) {
    if (game->indexed) return (id & ~UINT64_C(0x800)) == game->title;
    return !game->mixed || id >> 56 == 4;
}

// Some Switch 2 editions package their DLC with the Switch 1 prefix.
// Map only that pair and still check the entire owner and the nonzero index.
static inline uint64_t br_nup_addon_title(uint64_t game, uint64_t id) {
    if ((game >> 56) == 4 && (id >> 56) == 1) id ^= UINT64_C(5) << 56;
    const uint64_t mask = ~UINT64_C(0xfff);
    return (game & mask) && (id & 0xfff) && (id & mask) >= 0x1000 &&
           (id & mask) - 0x1000 == (game & mask) ? id : 0;
}

static inline bool br_nup_addon(uint64_t game, uint64_t id) {
    return br_nup_addon_title(game, id) != 0;
}
