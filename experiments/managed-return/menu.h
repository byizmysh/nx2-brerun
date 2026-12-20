// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "owner.h"

typedef enum { BR_GAME, BR_RESUME_ROW, BR_LIBRARY_ROW, BR_CONFIRM } BrChoice;
typedef struct { BrChoice choice; bool chord; } BrExitMenu;

// Both buttons must be released before a new chord. Never execute teardown
// inline, even when the frame is being presented on the owner's thread.
static inline void br_exit_input(BrExitMenu *menu, BrOwner *owner, bool plus,
                               bool minus, bool move, bool accept, bool back) {
    if (atomic_load(&owner->phase)!=BR_PLAYING) { menu->choice=BR_GAME; return; }
    if (!plus && !minus) menu->chord=false;
    if (plus && minus && !menu->chord) {
        menu->chord=true;
        menu->choice=menu->choice==BR_GAME?BR_RESUME_ROW:BR_GAME;
        return;
    }
    if (menu->chord || menu->choice==BR_GAME) return;
    if (back) menu->choice=menu->choice==BR_CONFIRM?BR_LIBRARY_ROW:BR_GAME;
    else if (move) menu->choice=menu->choice==BR_RESUME_ROW?BR_LIBRARY_ROW:BR_RESUME_ROW;
    else if (accept) {
        if (menu->choice==BR_LIBRARY_ROW) menu->choice=BR_CONFIRM;
        else {
            if (menu->choice==BR_CONFIRM) br_request_return(owner);
            menu->choice=BR_GAME;
        }
    }
}
