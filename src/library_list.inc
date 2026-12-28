// SPDX-License-Identifier: GPL-2.0-only
static void draw_game_list(Browser *b) {
    enum { STRIDE=(GRID_BOTTOM-GRID_Y+4)/GAME_PAGE, WIDTH_LEFT=1123 };
    const int ROW=STRIDE-4-br_spacing()/2;
    const size_t count=br_card_visible(b->items,b->count);
    const size_t first=br_list_first(b->selected,GAME_PAGE);
    for (size_t j=0;j<GAME_PAGE && first+j<count;j++) {
        const size_t index=first+j;
        const Entry *game=&b->items[index];
        const bool active=index==b->selected, blocked=host_blocks_game(b,game);
        const bool switch2=game_is_switch2(game);
        const bool switch1=!switch2 && (game->switch1 || game->title_id>>56==1);
        const unsigned bg=active ? ACTIVE_CARD : CARD;
        const int x=GRID_X,y=GRID_Y+(int)j*STRIDE;
#ifdef BR_POINTER_UI
        br_bind(&hit_map,x,y,WIDTH_LEFT,ROW,BR_HIT_ENTRY,index);
#endif
        rounded_panel(x,y,WIDTH_LEFT,ROW,12,bg,bg);
        if (active) rect(x+3,y+10,4,ROW-20,blocked ? GOLD : TEAL);
        artwork(b,game,x+14,y+(ROW-72)/2,72,72);
        int start=x+100;
        if (game->favorite) {
            rect(start,y+17,14,12,GOLD);
            for (int k=0;k<7;k++) {
                rect(start,y+29+k,7-k,1,GOLD);
                rect(start+7+k,y+29+k,7-k,1,GOLD);
            }
            start+=26;
        }
        text(start,y+10,display_name(game),active ? TEAL : TEXT,bg,br_info_text(BODY_TEXT),x+789-start);
        const char *platform=game->switch2_edition ? "S2 Edition" : switch2 ? "Switch 2" : switch1 ? "Switch 1" : "Unknown";
        text(x+100,y+48,platform,switch2 ? SWITCH2_INK : switch1 ? SWITCH1_INK : MUTED,bg,DETAIL_TEXT,118);
        char info[160],size[40];
        bytes_label(size,sizeof size,game->bytes);
        snprintf(info,sizeof info,"%s%s%s%s%s",entry_type(game),game->display_version[0] ? "   ·   " : "",
            game->display_version,game->bytes ? "   ·   " : "",game->bytes ? size : "");
        text(x+223,y+48,info,MUTED,bg,card_prefs.large[br_tv_ui]?BODY_TEXT:DETAIL_TEXT,566);
        const char *status=blocked ? "Switch 2 only" : game_readiness(game);
        const bool hint=!strcmp(status,"Ready") && suggest_switch1_host(b,game);
        if (hint) status="Switch 1 preferred";
        const bool ready=!strcmp(status,"Ready");
        const unsigned color=ready ? TEAL : GOLD;
        const IzMenuIcon icon=ready ? MENU_ICON_CHECK : blocked || hint ? MENU_ICON_GAMEPAD_2 :
            game->incomplete ? MENU_ICON_FILE_SEARCH : MENU_ICON_DOWNLOAD;
        menu_icon(x+827,y+27,icon,32,color);
        text(x+870,y+28,status,color,bg,FOOTER_TEXT,242);
    }
    if (count>GAME_PAGE) {
        const int track=GRID_BOTTOM-GRID_Y;
        const size_t pages=1+(count-1)/GAME_PAGE;
        const int thumb=track/pages<38 ? 38 : (int)(track/pages);
        const int top=(int)((track-thumb)*(first/GAME_PAGE)/(pages-1));
        rounded_panel(1220,GRID_Y,6,track,3,OUTLINE,OUTLINE);
        rounded_panel(1220,GRID_Y+top,6,thumb,3,TEAL,TEAL);
    }
}
