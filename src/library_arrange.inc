// SPDX-License-Identifier: GPL-2.0-only
static void card_begin_move(Browser *b) {
    if (card_view.type>BR_SWITCH2) {
        card_tools.status="Open the parent view to change its order.";
        return;
    }
    if (!br_cards.dir[0] || b->selected>=b->count || !b->items[b->selected].title_id) {
        card_tools.status="Select a game with a known title ID on a writable card.";
        return;
    }
    // A view first opened while its card catalog was offline shows the
    // main order. Rebuild once on reconnection, retaining the selected game.
    const unsigned scope=card_view.type;
    const bool retry=scope && !br_loaded_folders(&br_cards,scope);
    if (!br_order_for_view(&br_cards,&card_tools.order,scope,b->items,b->count,b->selected)) {
        // br_order_for_view only opens the catalog after checking membership.
        const BrCards *restored=retry ? br_loaded_folders(&br_cards,scope) : NULL;
        if (restored && restored->ordered) card_reselect(b);
        if (!restored || !restored->ordered || scope!=card_view.type ||
            !br_order_for_view(&br_cards,&card_tools.order,scope,b->items,b->count,b->selected)) {
            card_tools.status="Could not read this view. Check the SD card and try again.";
            return;
        }
    }
    card_tools.reset_order=false;
    card_tools.page=CARD_ARRANGE;
}

static void card_move_input(Browser *b,u64 keys) {
    BrCardOrder *order=&card_tools.order;
    if (keys&HidNpadButton_B) {
        br_card_order_end(order);
        card_tools.page=CARD_MAIN;
        return;
    }
    if (keys==HidNpadButton_Y) {
        card_tools.reset_order=!card_tools.reset_order;
        return;
    }
    if (keys==HidNpadButton_A) {
        if (!order->rows || order->cursor>=order->count || order->scope!=card_view.type ||
            order->visible_count!=br_card_visible(b->items,b->count) || b->selected>=b->count ||
            order->rows[order->cursor].id!=b->items[b->selected].title_id) {
            card_tools.status="The selected game changed. Go back and try again.";
            return;
        }
        for (size_t i=0;i<order->count;i++) {
            size_t index=order->rows[i].index;
            if (index>=b->count || b->items[index].hidden || b->items[index].title_id!=order->rows[i].id) {
                card_tools.status="Library changed. Go back and try again.";
                return;
            }
        }
        if (!br_commit_view_order(&br_cards,order,card_tools.reset_order)) {
            card_tools.status="Order not saved. Check the SD card and reopen BreRun.";
            return;
        }
        br_card_order_end(order);
        card_tools.page=CARD_MAIN;
        card_reselect(b);
        b->dialog=DIALOG_NONE;
        return;
    }
    if (card_tools.reset_order || !order->count) return;
    size_t i=order->cursor;
    if (keys&grid_up) i=i ? i-1 : 0;
    else if (keys&grid_down) i++;
    else if (keys==HidNpadButton_L) i=i>CARD_LIST_ROWS ? i-CARD_LIST_ROWS : 0;
    else if (keys==HidNpadButton_R) i+=CARD_LIST_ROWS;
    br_card_order_move(order,i<order->count ? i : order->count-1);
}
