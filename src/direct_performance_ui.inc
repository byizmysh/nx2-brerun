// SPDX-License-Identifier: GPL-2.0-only
static void draw_performance(const Browser *b,const Entry *game) {
    static const char *const titles[]={"Frame rate limit","CPU boost","Display mode","Variable refresh rate",
        "Docked speeds","FSR 1","CPU cores","Compatibility memory","Display refresh rate","3D resolution"};
    static const char *const values[][9]={
        {"Game default","Unlocked","30 FPS","40 FPS","60 FPS","120 FPS"},{"Game default","On"},
        {"System","Handheld","Docked"},{"System","On","Off"},
        {"Off","On"},{"Off","On","Sharper"},
        {"Game default","Up to 6"},{"Auto","1024 MiB","2048 MiB","3072 MiB","3584 MiB"},
        {"Auto","60 Hz request","120 Hz request"},{"Game default","360p","480p","540p","720p","900p","1080p","1440p","2160p"}
    };
    static const char *const notes[]={
        "Some games run too fast when unlocked. Refresh rate is not FPS.",
        "A sustained CPU boost can slow down the GPU.",
        "Docked rendering may need more graphics memory.",
        "Requires a compatible display and game.",
        "Only while connected to a charger. Watch battery and heat.",
        "Requires extra memory. Turn off if loading fails.",
        "Uses available cores only. Some games prefer their default.",
        "More memory here leaves less for the game. Use Auto first.",
        "Auto requests 120 Hz for 40 or 120 FPS. The display may decline.",
        "Uses up to 256 MiB extra. Reset if graphics break or the game stops."
    };
    static const IzMenuIcon icons[]={MENU_ICON_MONITOR,MENU_ICON_CPU,MENU_ICON_MONITOR,MENU_ICON_MONITOR,
        MENU_ICON_GAMEPAD_2,MENU_ICON_SETTINGS_2,MENU_ICON_CPU,MENU_ICON_MEMORY_STICK,MENU_ICON_MONITOR,MENU_ICON_MONITOR};
    const bool classic=switch1_can_direct(game);
    const unsigned count=br_tuning_rows(classic);
    const BrPerformance *perf=&b->settings.performance;
    char title[64];
    if (classic) snprintf(title,sizeof title,"Direct performance   %u/%u",b->perf_cursor+1,count+1);
    else strcpy(title,"Direct performance");
    game_menu_page(title,display_name(game),MENU_ICON_CPU);
    text(GAME_MENU_X,GAME_MENU_CONTEXT_Y,"Experimental",GOLD,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
    int y=GAME_MENU_BODY_Y;
    const unsigned selected=br_tuning_row(b->perf_cursor,classic);
    const unsigned first=b->perf_cursor>7?b->perf_cursor-7:0;
    for (unsigned row=first;row<count && row<first+8;++row,y+=GAME_MENU_ROW_STEP) {
        const unsigned i=br_tuning_row(row,classic);
        const unsigned value=perf->value[i]<br_choices(i,classic)?perf->value[i]:0;
        const char *detail=values[i][value];
        char forced[80];
        if (classic && i==BR_PACING && perf->value[BR_FORCE_FPS]) {
            snprintf(forced,sizeof forced,"Forced %s FPS  ·  A to stop",br_engine_preference(*perf,"forcefps"));
            detail=forced;
        }
        if (!classic && i==BR_BOOST && value) detail="Only while loading game modules";
        if (!classic && i==BR_PACING && b->settings.native_nvn) detail="Inactive while Native NVN is on";
        if (i==BR_RENDER || i==BR_BOOST || i==BR_PACING || i==BR_REFRESH || i==BR_POWER || i==BR_CORES || i==BR_COMPAT)
            menu_row_status(y,titles[i],detail,selected==i,false,icons[i],false,"",GOLD);
        else game_menu_icon_row_with_action(y,titles[i],detail,selected==i,false,icons[i],false);
    }
    if (count<first+8) game_menu_icon_row(y,"Reset performance","Keep language, save slots, mods and DLC",
                       b->perf_cursor==count,false,MENU_ICON_ROTATE_CCW);
    const char *note=b->perf_cursor<count?notes[selected]:"Applies to this game only.";
    if (classic && selected==BR_RENDER && perf->value[BR_RENDER]>4)
        note="Internal rendering only. Higher sizes can reduce FPS or cause glitches. If buffers do not fit, the game keeps its own resolution.";
    if (classic && selected==BR_PACING && perf->value[BR_FORCE_FPS])
        note="Forcing FPS may change game speed and audio timing.";
    if (!classic && selected==BR_BOOST) note="Normal CPU and GPU settings return before gameplay.";
    if (classic && selected==BR_VRR && !iz_overlay_enabled(b->settings.hud_override,b->original_global_settings.show_hud) && br_needs_overlay(*perf))
        note="This choice needs the overlay engine. Its panel stays hidden.";
    if (classic && selected==BR_FSR && !perf->value[BR_FSR])
        note="Choose On or Sharper before launch to reserve FSR memory.";
    wrapped_title(GAME_MENU_X,y+GAME_MENU_ROW_STEP+8,note,DETAIL_TEXT,GAME_MENU_WIDTH);
}
