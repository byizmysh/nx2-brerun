// SPDX-License-Identifier: GPL-2.0-only
static void card_select_view(Browser *b) {
    unsigned i=card_tools.row;
    BrCardView candidate={.type=i>=BR_GROUP ? BR_GROUP : i};
    if (i==BR_SEARCH && !card_text("Game name, file or title ID","",candidate.query,sizeof candidate.query,64)) return;
    if (i>=BR_GROUP) {
        if (i-BR_GROUP>=card_tools.group_count) return;
        candidate.scope=card_tools.scope;
        strcpy(candidate.query,card_tools.groups[i-BR_GROUP]);
    }
    if (candidate.type && !br_card_view(&br_cards,b->items,b->count,&candidate)) {
        br_card_view(&br_cards,b->items,b->count,&card_view);
        // The last favorite or the last game of a generation can disappear.
        // Leave the actual library intact but keep its folder tools reachable.
        if (i>=BR_FAVORITES && i<=BR_SWITCH2) {
            const BrCards *folders=br_loaded_folders(&br_cards,i);
            if (!folders) {
                card_tools.status="Cannot read this view's collections. Check the SD card.";
                return;
            }
            for (size_t j=0;j<folders->count;j++) {
                if (!folders->rows[j].collection[0]) continue;
                card_show_groups(b,CARD_VIEWS,i);
                if (card_tools.group_count) {
                    card_tools.row=BR_GROUP;
                    card_tools.status="No games in this view. You can still manage its collections.";
                }
                return;
            }
        }
        card_tools.status="No matching games. Your current view has been kept.";
        return;
    }
    b->restore_card_view=false;
    card_view=candidate;
    card_reselect(b);
    card_submenu(b,CARD_MAIN);
    b->dialog=DIALOG_NONE;
    if (!br_remember_view(br_cards.dir,&card_prefs,&card_view))
        notice(b,"View not saved. Check the SD card.");
}

static void card_return_to_shelf(Browser *b) {
    // Resolve the previous name before resetting the library. Keep the focus
    // on the selected title even if its grid position changes in the parent view.
    card_tools.status=NULL;
    card_submenu(b,CARD_VIEWS);
    card_tools.from_library=true;
    b->restore_card_view=false;
    card_view=(BrCardView){.type=card_view.type==BR_GROUP ? card_view.scope : BR_ALL};
    card_reselect(b);
    b->dialog=DIALOG_CARDS;
}

static void card_shelf_input(Browser *b,u64 keys) {
    if (keys&HidNpadButton_B) {
        if (card_tools.from_library) {
            b->dialog=DIALOG_NONE;
            if (!br_remember_view(br_cards.dir,&card_prefs,&card_view))
                notice(b,"View not saved. Check the SD card.");
        }
        card_submenu(b,CARD_MAIN);
        card_tools.from_library=false;
        return;
    }
    int step=0;
    if (keys&HidNpadButton_L) step=-BR_SHELF_SIZE;
    else if (keys&HidNpadButton_R) step=BR_SHELF_SIZE;
    else if (keys&grid_up) step=-BR_SHELF_COLS;
    else if (keys&grid_down) step=BR_SHELF_COLS;
    else if (keys&(HidNpadButton_Left|HidNpadButton_StickLLeft)) step=-1;
    else if (keys&(HidNpadButton_Right|HidNpadButton_StickLRight)) step=1;
    else if (keys==HidNpadButton_A) { card_select_view(b); return; }
    card_tools.row=br_shelf_step(card_tools.row,BR_GROUP+card_tools.group_count,step);
}
