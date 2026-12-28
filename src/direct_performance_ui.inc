// SPDX-License-Identifier: GPL-2.0-only
static void draw_performance(const Browser *b,const Entry *game) {
    static const char *const titles[]={"Frame rate limit","CPU boost","Display mode","Variable refresh rate",
        "Docked speeds","FSR 1","CPU cores","Compatibility memory","Display refresh rate","3D resolution",
        [BR_PORTABLE_CAP]="Handheld limit",[BR_TV_CAP]="Docked limit",
        [BR_PORTABLE_PRESET]="Handheld preset",[BR_TV_PRESET]="Docked preset",
        [BR_CHARGE_CAP]="Charging limit",[BR_CHARGE_RENDER]="Charging resolution"};
    static const char *const values[][10]={
        {"Game default","Unlocked","30 FPS","40 FPS","60 FPS","120 FPS"},{"Game default","On"},
        {"System","Handheld","Docked"},{"System","On","Off"},
        {"Off","On"},{"Off","On","Sharper","Auto (experimental)"},
        {"Game default","Up to 6"},{"Auto","1024 MiB","2048 MiB","3072 MiB","3584 MiB"},
        {"Auto","60 Hz request","120 Hz request"},{"Game default","360p","480p","540p","720p","900p","1080p","1440p","2160p"},
        [BR_PORTABLE_CAP]={"Use frame rate limit","30 FPS","40 FPS","60 FPS","120 FPS"},
        [BR_TV_CAP]={"Use frame rate limit","30 FPS","40 FPS","60 FPS","120 FPS"},
        [BR_CHARGE_CAP]={"Use handheld limit","30 FPS","40 FPS","60 FPS","120 FPS"},
        [BR_CHARGE_RENDER]={"Use handheld settings","Game default","360p","480p","540p","720p","900p","1080p","1440p","2160p"}
    };
    static const char *const presets[]={"Use Custom","Game defaults","Stable  ·  30 FPS","Performance","540p","900p","1080p"};
    static const char *const notes[]={
        "Some games run too fast when unlocked. Refresh rate is not FPS.",
        "A sustained CPU boost can slow down the GPU.",
        "Docked rendering may need more graphics memory.",
        "Requires a compatible display and game.",
        "Only while connected to a charger. Watch battery and heat.",
        "Requires extra memory. Turn off if loading fails.",
        "Uses available cores only. Some games prefer their default.",
        "More memory here leaves less for the game. Use Auto first.",
        "The display can decline a request. Check Last run for the reported rate.",
        "Uses up to 256 MiB extra. Reset if graphics break or the game stops.",
        [BR_PORTABLE_CAP]="Applies in handheld mode. Check Last run before raising the limit.",
        [BR_PORTABLE_PRESET]="At launch this replaces Custom except for FPS limits. Restart to switch presets.",
        [BR_TV_PRESET]="At launch this replaces Custom except for FPS limits. Restart to switch presets.",
        [BR_CHARGE_CAP]="Follows cable changes after a short delay. The docked limit takes priority.",
        [BR_CHARGE_RENDER]="Restart after a cable change. Higher resolutions can reduce FPS and use more memory.",
        [BR_TV_CAP]="Applies in docked mode. Check Last run before raising the limit."
    };
    static const IzMenuIcon icons[]={MENU_ICON_MONITOR,MENU_ICON_CPU,MENU_ICON_MONITOR,MENU_ICON_MONITOR,
        MENU_ICON_GAMEPAD_2,MENU_ICON_SETTINGS_2,MENU_ICON_CPU,MENU_ICON_MEMORY_STICK,MENU_ICON_MONITOR,MENU_ICON_MONITOR,
        [BR_PORTABLE_CAP]=MENU_ICON_GAMEPAD_2,[BR_TV_CAP]=MENU_ICON_MONITOR,
        [BR_PORTABLE_PRESET]=MENU_ICON_GAMEPAD_2,[BR_TV_PRESET]=MENU_ICON_MONITOR,
        [BR_CHARGE_CAP]=MENU_ICON_GAMEPAD_2,[BR_CHARGE_RENDER]=MENU_ICON_MONITOR};
    const bool classic=switch1_can_direct(game);
    const unsigned count=br_profile_rows(b->settings.performance,classic);
    const BrPerformance *perf=&b->settings.performance;
    char position[40];
    snprintf(position,sizeof position,"%u / %u",b->perf_cursor+1,count+1);
    game_menu_page("Direct performance",display_name(game),MENU_ICON_CPU);
    game_menu_context(settings_dirty(b) ? "Experimental  ·  Unsaved changes" : "Experimental",GOLD,position);
    int y=GAME_MENU_BODY_Y;
    const unsigned selected=b->perf_cursor && b->perf_cursor<count ? br_tuning_row(b->perf_cursor-1,classic) : BR_PROFILE;
    const unsigned profile=perf->value[BR_PROFILE];
    const bool parked=classic && br_custom_parked(*perf);
    const char *summaries[]={classic ?
        "After a graphics memory failure, Auto tries handheld mode if this host's limit is no higher. Select Custom to override." :
        "Game defaults. Select Custom to edit individual settings.",
        parked ? "30 FPS limit. Select Custom to keep in-game graphics changes." :
        classic ? "30 FPS limit. Game resolution and clocks." :
        b->settings.native_nvn ? "Unavailable while Native NVN is on." : "30 FPS limit when the in-game menu or HUD is enabled.",
        parked ? "Requests 720p where supported. Select Custom to keep in-game graphics changes." :
        classic ? "Request 720p on supported games. This may change image quality." :
                  "Accelerate module loading only. Normal clocks during gameplay.",
        "Edit individual settings below. Presets keep your custom values."};
    const unsigned first=b->perf_cursor>7?b->perf_cursor-7:0;
    for (unsigned row=first;row<count && row<first+8;++row,y+=GAME_MENU_ROW_STEP) {
        if (!row) {
            menu_row_status(y,"Profile",br_profiles[profile],!b->perf_cursor,false,MENU_ICON_CPU,false,"<  >",TEAL);
            continue;
        }
        const unsigned i=br_tuning_row(row-1,classic);
        const unsigned value=perf->value[i]<br_choices(i,classic)?perf->value[i]:0;
        const bool preset=i==BR_PORTABLE_PRESET || i==BR_TV_PRESET;
        const char *detail=preset ? presets[value] : values[i][value];
        if (preset && value==3) detail=classic ? "Performance  ·  720p" : "Performance  ·  Faster loading";
        char forced[80];
        if (classic && i==BR_PACING && perf->value[BR_FORCE_FPS]) {
            snprintf(forced,sizeof forced,"Forced %s FPS  ·  A to stop",br_engine_preference(*perf,"forcefps"));
            detail=forced;
        }
        if (!classic && i==BR_BOOST && value) detail="Only while loading game modules";
        if (!classic && i!=BR_BOOST && b->settings.native_nvn) {
            menu_row_status(y,titles[i],"Native NVN controls presentation",selected==i,false,icons[i],false,"Inactive",MUTED);
            continue;
        }
        if (i==BR_RENDER || i==BR_BOOST || i==BR_PACING || i==BR_REFRESH || i==BR_POWER || i==BR_CORES || i==BR_COMPAT)
            menu_row_status(y,titles[i],detail,selected==i,false,icons[i],false,"",GOLD);
        else game_menu_icon_row_with_action(y,titles[i],detail,selected==i,false,icons[i],false);
    }
    if (count<first+8) {
        game_menu_icon_row(y,"Reset performance","Keep language, save slots, mods and DLC",
                           b->perf_cursor==count,false,MENU_ICON_ROTATE_CCW);
        y += GAME_MENU_ROW_STEP;
    }
    menu_track(first,8,count+1,y-GAME_MENU_BODY_Y-GAME_MENU_ROW_GAP);
    const char *note=!b->perf_cursor ? summaries[profile] : b->perf_cursor<count ?
        notes[selected] : "Reset this game to Auto and clear its custom settings.";
    if (classic && selected==BR_RENDER && perf->value[BR_RENDER]>4)
        note="Internal rendering only. Higher sizes can reduce FPS or cause glitches. If buffers do not fit, the game keeps its own resolution.";
    if (classic && selected==BR_PACING && perf->value[BR_FORCE_FPS])
        note="Forcing FPS may change game speed and audio timing.";
    if (!classic && b->perf_cursor<count && (selected==BR_PORTABLE_CAP || selected==BR_TV_CAP))
        note="Needs the in-game menu or HUD. Follows the display mode reported by the game.";
    if (!classic && selected==BR_CHARGE_CAP)
        note="Follows cable changes after a short delay. Needs the menu or HUD. Docked limit takes priority.";
    if (!classic && b->perf_cursor && b->perf_cursor<count && selected!=BR_BOOST && b->settings.native_nvn) note="Turn off Native NVN to edit this setting.";
    if (!classic && selected==BR_BOOST) note="Normal CPU and GPU settings return before gameplay.";
    if (!classic && (selected==BR_PORTABLE_PRESET || selected==BR_TV_PRESET) && !b->settings.native_nvn)
        note="Replaces Custom at launch. FPS limits still apply. Stable needs the menu or HUD.";
    if (classic && selected==BR_VRR && !iz_overlay_enabled(b->settings.hud_override,b->original_global_settings.show_hud) && br_needs_overlay(*perf))
        note="This choice needs the overlay engine. Its panel stays hidden.";
    if (classic && selected==BR_FSR && !perf->value[BR_FSR])
        note="Choose On, Sharper or Auto before launch to reserve FSR memory.";
    if (classic && selected==BR_FSR && perf->value[BR_FSR]==3)
        note="Auto uses spare GPU time for FSR 1. Without GPU timing the original picture is used.";
    wrapped_title(GAME_MENU_X,y+GAME_MENU_SECTION_GAP,note,DETAIL_TEXT,GAME_MENU_WIDTH);
    if (!b->perf_cursor && count==1 && b->last_run.serial) {
        y=menu_section(y+132,"LAST DIRECT RUN");
        wrapped_title(GAME_MENU_X,y,br_suggest(b)==BR_ADVICE_STABLE ?
            "Frequent slow frames. Open Last run to try Stable at 30 FPS." :
            br_tips[br_suggest(b)],DETAIL_TEXT,GAME_MENU_WIDTH);
    }
}
