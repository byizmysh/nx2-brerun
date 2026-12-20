// The card and ZL share one decision. Never consult a previous title's
// preference, block the library on storage, or change the saved default.
typedef enum { PLAY_ONLY, PLAY_READING, PLAY_LAYERED1, PLAY_DIRECT1, PLAY_LAYERED2, PLAY_DIRECT2 } LibraryAlternative;

static LibraryAlternative library_alternative(const Browser *b, const Entry *game) {
    if (b->view != VIEW_LIBRARY || b->dialog != DIALOG_NONE || b->recovery_retry ||
        !game || game->arm32 || game->directory || game->incomplete || host_blocks_game(b, game)) return PLAY_ONLY;
    if ((game->switch1 || game->loose) && switch1_can_direct(game)) {
        if (b->original_global_settings.route_error) return PLAY_ONLY;
        return b->original_global_settings.layered1 ? PLAY_DIRECT1 : PLAY_LAYERED1;
    }
    if (!quick_layered_game(b, game)) return PLAY_ONLY;
    if (!b->card_ready) return PLAY_READING;
    if (!b->card_details.route_known) return PLAY_ONLY;
    return b->card_details.direct ? PLAY_LAYERED2 : PLAY_DIRECT2;
}
// A suggestion does not make the game unavailable or change either key.
static bool suggest_switch1_host(const Browser *b, const Entry *game) {
    return b->host_platform==IZ_HOST_SWITCH2 && game && !game->directory &&
        (game->switch1 || game->loose) && !game_is_switch2(game) && switch1_can_direct(game);
}
// Leave the bottom command bar unchanged. The two routes live alongside
// the selected game's save information, even on the compact display.
static void play_key(int x, int w, bool primary, const char *label, bool experimental) {
    const unsigned fill = primary ? br_palette->action : br_palette==&br_themes[BR_CLASSIC] ? 0x243249 : CONTROL;
    const unsigned key_bg = primary ? TEAL : 0x384963;
    const char *key = primary ? "A" : "ZL";
    const int cap = primary ? 34 : 50, top = 855;
    rounded_panel(x,top,w,46,13,fill,fill);
    rounded_panel(x+10,top+6,cap,34,primary ? 17 : 10,key_bg,key_bg);
    text(x+10+(cap-text_width(key,DETAIL_TEXT))/2,top+10,key,primary ? BG : TEXT,key_bg,DETAIL_TEXT,cap);
    const int left=x+cap+21, room=w-cap-31-(experimental ? 34 : 0);
    text(left,top+8,label,primary ? TEAL : TEXT,fill,FOOTER_TEXT,room);
    if (experimental) menu_icon(x+w-42,top+7,MENU_ICON_FLASK_CONICAL,32,GOLD);
}

static bool draw_play_keys(const Browser *b, const Entry *game) {
    const LibraryAlternative alt = library_alternative(b,game);
    if (game && game->arm32 && !game->incomplete && !b->recovery_retry) {
        play_key(1284,234,true,"LayeredFS",false);
        text(1534,863,"32-bit game",MUTED,PANEL,DETAIL_TEXT,288);
        text(1289,910,"Requires a matching 32-bit donor",MUTED,PANEL,DETAIL_TEXT,538);
        return true;
    }
    if (alt == PLAY_ONLY || alt == PLAY_READING) return false;
    const bool classic = alt == PLAY_LAYERED1 || alt == PLAY_DIRECT1;
    const bool direct=alt==PLAY_LAYERED1 || alt==PLAY_LAYERED2;
    play_key(1284,234,true,direct ? "Direct" : "LayeredFS",alt==PLAY_LAYERED1 || alt==PLAY_DIRECT2);
    play_key(1528,304,false,direct ? "LayeredFS once" : "Direct once",alt==PLAY_LAYERED2 || alt==PLAY_DIRECT1);
    if (direct && suggest_switch1_host(b,game)) {
        rounded_panel(1284,905,548,33,10,HOST_WARNING_BG,HOST_WARNING_BG);
        menu_icon(1298,905,MENU_ICON_GAMEPAD_2,32,GOLD);
        text(1338,907,"Switch 1 host recommended",GOLD,HOST_WARNING_BG,FOOTER_TEXT,480);
    } else {
        const bool preferred = classic && direct && b->host_platform==IZ_HOST_SWITCH1;
        text(1289,910,preferred ? "Direct  ·  Recommended host in use" :
             "Each mode uses its own save slot",preferred ? 0x92d8b0 : MUTED,PANEL,DETAIL_TEXT,538);
    }
    return true;
}
