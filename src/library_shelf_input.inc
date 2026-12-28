// SPDX-License-Identifier: GPL-2.0-only
// Session only. Save the card when leaving a view, never while scrolling.
// A shared XCI path alone cannot identify the selected game.
typedef struct {
    BrCardView view;
    IzLibraryFocus cursor;
    uint64_t title;
} BrViewCursor;
static struct {
    BrViewCursor slots[BR_GROUP+16];
    BrViewCursor filtered[BR_SWITCH2+1][2];
    unsigned next_group;
    BrCardView search_parent;
} view_memory;

static BrViewCursor *card_cursor(const BrCardView *view,bool create) {
    if (br_dynamic_view(view->type))
        return &view_memory.filtered[view->scope][view->type==BR_ATTENTION];
    if (view->type!=BR_GROUP) return &view_memory.slots[view->type];
    for (unsigned i=BR_GROUP;i<sizeof view_memory.slots/sizeof *view_memory.slots;i++) {
        BrViewCursor *slot=&view_memory.slots[i];
        if (slot->view.type==BR_GROUP && slot->view.scope==view->scope &&
            !strcmp(slot->view.query,view->query)) return slot;
    }
    return create ? &view_memory.slots[BR_GROUP+view_memory.next_group++%16] : NULL;
}

static void card_change_view(Browser *b,BrCardView next) {
    if (b->selected<b->count) {
        const IzLibraryEntry *e=&b->items[b->selected];
        BrViewCursor *slot=card_cursor(&card_view,true);
        slot->view=card_view;
        slot->title=e->title_id;
        slot->cursor.offset=library_focus_offset(b);
        slot->cursor.member=e->collection ? e->title_id : 0;
        strcpy(slot->cursor.path,e->name);
    }
    if (next.type==BR_SEARCH && card_view.type!=BR_SEARCH) view_memory.search_parent=card_view;
    b->restore_card_view=false;
    card_view=next;
    card_reselect(b);
    if (!b->count) return;
    const BrViewCursor *saved=card_cursor(&card_view,false);
    if (saved && saved->cursor.path[0] && !strcmp(saved->view.query,card_view.query)) {
        for (size_t i=0;i<b->count && !b->items[i].hidden;i++) {
            const IzLibraryEntry *e=&b->items[i];
            if (e->title_id==saved->title && (e->collection ? e->title_id : 0)==saved->cursor.member &&
                !strcmp(e->name,saved->cursor.path)) {
                position_library_card(b,i,saved->cursor.offset);
                return;
            }
        }
    }
    if (card_view.type==BR_RECENT) position_library_card(b,0,0);
}

static void card_choose_view(Browser *b,unsigned i) {
    BrCardView candidate={.type=i>=BR_GROUP ? BR_GROUP : i};
    if (i<=BR_SWITCH2 && br_dynamic_view(card_tools.status_filter))
        candidate=(BrCardView){.type=card_tools.status_filter,.scope=i};
    if (i==BR_SEARCH && !card_text("Game name, file or title ID",card_view.type==BR_SEARCH ? card_view.query : "",
            candidate.query,sizeof candidate.query,64)) return;
    if (i>=BR_GROUP) {
        if (i-BR_GROUP>=card_tools.group_count) return;
        candidate.scope=card_tools.scope;
        strcpy(candidate.query,card_tools.groups[i-BR_GROUP]);
    }
    if (candidate.type && !br_card_view(&br_cards,b->items,b->count,&candidate)) {
        br_card_view(&br_cards,b->items,b->count,&card_view);
        // The last favorite or the last game of a generation can disappear.
        // Leave the actual library intact but keep its folder tools reachable.
        if (!br_dynamic_view(candidate.type) && i>=BR_FAVORITES && i<=BR_SWITCH2) {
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
        card_tools.status=i==BR_RECENT ? "No recent launch attempts in this library." :
            "No matching games. Your current view has been kept.";
        return;
    }
    card_change_view(b,candidate);
    card_submenu(b,CARD_MAIN);
    b->dialog=DIALOG_NONE;
    if (!br_remember_view(br_cards.dir,&card_prefs,&card_view))
        notice(b,"View not saved. Check the SD card.");
}

static void card_select_view(Browser *b) {
    card_choose_view(b,card_tools.row);
}

static void card_return_to_shelf(Browser *b) {
    if (card_view.type==BR_SEARCH) {
        card_change_view(b,view_memory.search_parent);
        b->dialog=DIALOG_NONE;
        return;
    }
    // Highlight the previous collection on the shelf before restoring the parent.
    card_tools.status=NULL;
    card_submenu(b,CARD_VIEWS);
    card_tools.from_library=true;
    card_change_view(b,(BrCardView){.type=card_view.type==BR_GROUP ? card_view.scope : BR_ALL});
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
    if (card_tools.row<=BR_SWITCH2 && keys==HidNpadButton_Y) {
        card_tools.status_filter=card_tools.status_filter==BR_READY ? BR_ATTENTION :
            card_tools.status_filter==BR_ATTENTION ? 0 : BR_READY;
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
