#pragma once
#include "library_cache.h"
#include "save_history.h"

typedef struct {
    char route[128], accounts[128], mods[200], profile[96];
} IzGameCardDetails;

static inline IzGameCardDetails iz_direct_card(void) {
    return (IzGameCardDetails){.route="Direct loader  /  save/", .accounts="Per-game save folder",
                               .mods="RomFS sets apply to LayeredFS"};
}

void iz_game_card_read(const char *self, const IzLibraryEntry *game, bool host_usable,
                       uint64_t host_title, void (*names)(IzSaveProfiles *), IzGameCardDetails *out);
