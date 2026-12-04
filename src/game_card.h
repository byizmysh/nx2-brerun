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
    bool direct;
    char slot_path[IZ_HISTORY_PATH];
    IzCardTimes times;
} IzGameCardDetails;

// Keep recent cards in RAM during a visit to the library. Edits and rescans
// invalidate the cache. External changes can be reused only for a short time.
#define IZ_CARD_SETTLE_NS UINT64_C(200000000)
#define IZ_CARD_BASICS_NS UINT64_C(32000000)
#define IZ_CARD_RECENT_COUNT 16
#define IZ_CARD_REUSE_NS UINT64_C(10000000000)
typedef struct {
    IzLibraryEntry game;
    IzGameCardDetails details;
    uint64_t read_at;
} IzRecentCard;

/* Static host-preview fixture. Live cards always read the per-title selector. */
static inline IzGameCardDetails iz_direct_card(void) {
    return (IzGameCardDetails){.route="Direct loader  /  Slot 1", .accounts="Choose a slot in Saved data",
        .mods="RomFS sets apply to LayeredFS", .slot=1, .direct=true};
}

void iz_game_card_read(const char *self, const IzLibraryEntry *game, bool host_usable,
                       uint64_t host_title, void (*names)(IzSaveProfiles *), IzGameCardDetails *out);
void iz_game_card_times(const char *self, const IzLibraryEntry *game, const IzGameCardDetails *details,
                        IzSaveContinue run, void *context, IzCardTimes *times);
