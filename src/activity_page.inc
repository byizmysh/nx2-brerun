// SPDX-License-Identifier: GPL-2.0-only
// Snapshot and account names are populated by the storage worker only.
static void br_activity_duration(char out[48],uint64_t ms) {
    snprintf(out,48,"%lluh %02um %02us",(unsigned long long)(ms/3600000),
        (unsigned)(ms/60000%60),(unsigned)(ms/1000%60));
}
static void br_activity_draw(const Browser *b) {
    const BrActivityPage *p=&b->activity;
    game_menu_page("Game activity",display_name(&b->options_game),MENU_ICON_USER_ROUND);
    if (b->storage_scan) {
        game_menu_context("Reading Direct sessions…",TEAL,"");
        return;
    }
    if (!p->book.serial) {
        game_menu_context(p->partial ? "Activity unavailable" : "No Direct sessions recorded",p->partial?GOLD:TEAL,"");
        menu_message(GAME_MENU_X,GAME_MENU_BODY_Y,GAME_MENU_WIDTH,3,p->partial ?
            "Could not read activity. Check the microSD card. Your saved games are unchanged." :
            "Only new Direct sessions appear here. LayeredFS runs outside BreRun, so its time cannot be measured.",MUTED);
        return;
    }
    const BrActivityRow *r=p->row ? p->book.rows+p->row-1 : &p->total;
    char name[80],position[48],amount[48];
    if (!p->row) strcpy(name,"All profiles");
    else if (p->row==1) strcpy(name,"No launch profile");
    else if (*p->names[p->row-1]) snprintf(name,sizeof name,"Launch profile  ·  %s",p->names[p->row-1]);
    else snprintf(name,sizeof name,"Profile ending in %08x",(unsigned)r->uid[0]);
    snprintf(position,sizeof position,"%u / %u",p->row+1,p->book.count+1);
    game_menu_context(name,TEAL,position);
    int y=GAME_MENU_BODY_Y;
    snprintf(amount,sizeof amount,"%llu",(unsigned long long)r->sessions);
    game_menu_icon_row_with_action(y,"Direct sessions",amount,false,false,MENU_ICON_GAMEPAD_2,false);
    br_activity_duration(amount,r->presented_ms);
    y+=GAME_MENU_ROW_STEP;
    game_menu_icon_row_with_action(y,"Time with frame activity",amount,false,false,MENU_ICON_MONITOR,false);
    br_activity_duration(amount,r->observed_ms);
    y+=GAME_MENU_ROW_STEP;
    game_menu_icon_row_with_action(y,"Estimated session time",amount,false,false,MENU_ICON_FILES,false);
    y=menu_section(y+GAME_MENU_ROW_STEP+GAME_MENU_SECTION_GAP,"HOW TO READ THESE TIMES");
    menu_message(GAME_MENU_X,y,GAME_MENU_WIDTH,3,
        "The estimate includes frame activity. Frame returns do not prove a visible picture or active play. Long gaps are skipped.",MUTED);
    menu_message(GAME_MENU_X,y+124,GAME_MENU_WIDTH,3,
        "Profiles reflect the Direct launch selection. In-game user changes and LayeredFS play time are not observable.",MUTED);
    if (p->partial) menu_message(GAME_MENU_X,y+248,GAME_MENU_WIDTH,2,
        "Showing a recovered checkpoint. Some activity may be missing.",GOLD);
}
