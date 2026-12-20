// SPDX-License-Identifier: GPL-2.0-only
static void draw_card_order(const Browser *b) {
    const BrCardOrder *order=&card_tools.order;
    char title[68];
    snprintf(title,sizeof title,"Move card  /  %s",br_section_label(order->scope));
    game_menu_page(title,b->selected<b->count ? display_name(&b->items[b->selected]) : "Library",MENU_ICON_LIST_CHECKS);
    int y=GAME_MENU_CONTEXT_Y;
    if (card_tools.reset_order) {
        text(GAME_MENU_X,y,order->scope ? "Use the order from All games?" :
            "Restore automatic sorting for all games?",GOLD,PANEL,BODY_TEXT,GAME_MENU_WIDTH);
        wrapped_title(GAME_MENU_X,y+70,order->scope ? "This clears the order for this view only. Your folders stay in place." :
            "Favorites, names, collections and covers will stay unchanged.",BODY_TEXT,GAME_MENU_WIDTH);
        y+=200;
    } else {
        const size_t start=order->cursor/CARD_LIST_ROWS*CARD_LIST_ROWS;
        char info[112];
        snprintf(info,sizeof info,"Position %u of %u  ·  Up / Down to move  ·  L / R to jump",
            (unsigned)order->cursor+1,(unsigned)order->count);
        text(GAME_MENU_X,y,info,TEAL,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
        y+=46;
        for (size_t i=start;i<order->count && i<start+CARD_LIST_ROWS;i++,y+=GAME_MENU_ROW_STEP) {
            const BrCardLocation *r=order->rows+i;
            if (r->index>=b->count || b->items[r->index].title_id!=r->id) break;
            const Entry *game=b->items+r->index;
            char pos[24];
            snprintf(pos,sizeof pos,"%u",(unsigned)i+1);
            snprintf(info,sizeof info,"%016llX",(unsigned long long)r->id);
            menu_row_status(y,display_name(game),info,i==order->cursor,false,
                game->favorite ? MENU_ICON_CHECK : MENU_ICON_GAMEPAD_2,false,pos,i==order->cursor ? TEAL : MUTED);
#ifdef BR_POINTER_UI
            br_bind(&hit_map,GAME_MENU_X,y,GAME_MENU_WIDTH,GAME_MENU_ROW_HEIGHT,BR_HIT_ROW,i);
#endif
        }
    }
    text(GAME_MENU_X,y+16,card_tools.status ? card_tools.status : card_tools.reset_order ?
        "Press Y to keep editing." : order->scope ? "Only this view changes. Copies of a game move together." :
        "Copies move together. New games appear after arranged cards.",
        card_tools.status ? GOLD : MUTED,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
}
