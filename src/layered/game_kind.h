// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>
#include <stdbool.h>

// Keep the Switch 1 importer authoritative for its already identified archives.
// Native NUPs are identified by their title. An Edition retains its Switch 1
// title but runs a Switch 2 program. Only old copies without an ID need hints.
static inline int iz_game_kind(bool bits32, uint64_t title, uint64_t program,
                               bool known_switch1, bool edition_hint) {
    if (bits32) return 4;
    if (known_switch1) return 1;
    if (title >> 56 == 4) return 2;
    if (title >> 56 != 1) return 1;
    if (program) return program >> 56 == 4 ? 3 : 1;
    return edition_hint ? 3 : 1;
}
