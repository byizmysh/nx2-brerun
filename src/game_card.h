#pragma once
#include "library_cache.h"
#include "save_history.h"

typedef enum { IZ_CARD_TIME_NONE, IZ_CARD_TIME_READING, IZ_CARD_TIME_FOUND, IZ_CARD_TIME_EMPTY,
               IZ_CARD_TIME_UNKNOWN, IZ_CARD_TIME_UNCONFIRMED } IzCardTimeState;
typedef struct { IzCardTimeState state; time_t when; } IzCardTime;
typedef struct { IzCardTime modified, snapshot; } IzCardTimes;
typedef struct {
    char route[128], accounts[128], mods[200], profile[96];
    unsigned slot;
    char slot_path[IZ_HISTORY_PATH];
    IzCardTimes times;
} IzGameCardDetails;

static inline IzGameCardDetails iz_direct_card(void) {
    return (IzGameCardDetails){.route="Direct loader  /  save/", .accounts="Per-game save folder",
                               .mods="RomFS sets apply to LayeredFS"};
}

void iz_game_card_read(const char *self, const IzLibraryEntry *game, bool host_usable,
                       uint64_t host_title, void (*names)(IzSaveProfiles *), IzGameCardDetails *out);
void iz_game_card_times(const char *self, const IzLibraryEntry *game, const IzGameCardDetails *details,
                        IzSaveContinue run, void *context, IzCardTimes *times);
