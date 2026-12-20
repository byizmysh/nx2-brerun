// SPDX-License-Identifier: GPL-2.0-only
#pragma once
enum { BR_SHELF_COLS=3, BR_SHELF_SIZE=9 };

// Horizontal navigation walks the entire catalog. Keep the column on vertical
// moves, except when the final row has fewer than three tiles.
static inline unsigned br_shelf_step(unsigned at,unsigned count,int step) {
    if (!count || at>=count) return 0;
    if (step<0) {
        if (at>=(unsigned)-step) return at+step;
        return step==-BR_SHELF_SIZE ? 0 : at;
    }
    unsigned next=at+step;
    if (next<count) return next;
    if (step==BR_SHELF_SIZE || (step==BR_SHELF_COLS &&
        at/BR_SHELF_COLS!=(count-1)/BR_SHELF_COLS)) return count-1;
    return at;
}
