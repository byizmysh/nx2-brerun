// SPDX-License-Identifier: GPL-2.0-only
static const char *const br_profiles[]={"Auto","Stable","Performance","Custom"};

static const char *const br_tips[]={
    "No Direct data available.",
    "The last run reported a fault. Check Diagnostics before changing settings.",
    "Run again with this host before comparing performance.",
    "The selected profile has changed. Run again to compare results.",
    "Too few recent frames. Try again during gameplay.",
    "Uneven frame pacing. Stable needs the in-game menu or HUD with Native NVN off.",
    "Little graphics memory left at peak. Avoid increasing resolution or enabling extra filters.",
    "Frequent slow frames. Try Stable at 30 FPS. Press A to preview the setting, then X to save.",
    "No change suggested from this sample.",
    "Game revision changed or could not be checked. Compare the same update before tuning.",
    "The selected limit does not match this display. Try 30 or 60 FPS.",
    "The display reported 120 Hz. Try 40 FPS for more even frame intervals.",
    "RomFS read errors. Check game files and the connection before tuning FPS.",
    "The power profile changed. Restart in this mode to apply startup settings before comparing performance."
};
static void br_metric_line(int y,const char *key,const char *value,unsigned color) {
    int width=text_width(value,DETAIL_TEXT);
    if (width>GAME_MENU_WIDTH-330) width=GAME_MENU_WIDTH-330;
    text(GAME_MENU_X,y,key,MUTED,PANEL,DETAIL_TEXT,320);
    text(GAME_MENU_END-width,y,value,color,PANEL,DETAIL_TEXT,width+2);
}
static double br_shader_rate(uint32_t hits,uint32_t misses) {
    return hits ? 100.0*hits/((double)hits+misses) : 0.0;
}
static void br_draw_stream(const BrRun *r) {
    const int line=GAME_MENU_ROW_STEP-18;
    int y=menu_section(GAME_MENU_BODY_Y,"ROMFS READS");
    char v[112];
    if (r->reads) {
        if (r->read_us) snprintf(v,sizeof v,"%.1f MiB/s  ·  %u reads",
            (double)r->read_bytes*1000000/1048576/r->read_us,r->reads);
        else snprintf(v,sizeof v,"%u reads",r->reads);
        br_metric_line(y,"During reads",v,TEXT); y+=line;
        snprintf(v,sizeof v,"%u",r->pauses);
        br_metric_line(y,"Reads of 50 ms or more",v,TEXT); y+=line;
        if (r->worst_ms) snprintf(v,sizeof v,"%u ms",r->worst_ms);
        else strcpy(v,"<1 ms");
        br_metric_line(y,"Longest read",v,TEXT); y+=line;
    } else {
        br_metric_line(y,"Successful reads","Not observed",MUTED); y+=line;
    }
    if (r->reads || r->read_errors) {
        snprintf(v,sizeof v,"%u",r->read_errors);
        br_metric_line(y,"Read errors",v,r->read_errors ? GOLD : TEXT); y+=line;
    }
    y=menu_section(y+GAME_MENU_GROUP_GAP,"SHADER TRANSLATIONS");
    if (r->hits || r->misses) snprintf(v,sizeof v,"%u hits  ·  %u misses",r->hits,r->misses);
    else strcpy(v,"No pack lookups observed");
    br_metric_line(y,"Program lookups",v,TEXT); y+=line;
    y=menu_section(y+GAME_MENU_GROUP_GAP,"CURRENT / PREVIOUS RUN");
    if (r->read_errors) {
        br_metric_line(y,"Comparison","Skipped after read errors",GOLD); y+=line;
    } else if (r->previous_p95 && (r->timing&65535)) {
        unsigned p95=r->timing&65535;
        snprintf(v,sizeof v,"%u%s / %u%s ms",p95,p95==256?"+":"",
                 r->previous_p95,r->previous_p95==256?"+":"");
        br_metric_line(y,"Frame interval P95",v,TEAL); y+=line;
        // Older reports do not distinguish sub-ms reads from missing reads in the previous run.
        if (!r->reads || !r->previous_worst) strcpy(v,"No matching sample");
        else if (!r->worst_ms) snprintf(v,sizeof v,"<1 / %u ms",r->previous_worst);
        else snprintf(v,sizeof v,"%u / %u ms",r->worst_ms,r->previous_worst);
        br_metric_line(y,"Longest read",v,TEXT); y+=line;
        if ((r->hits || r->misses) && (r->previous_hits || r->previous_misses))
            snprintf(v,sizeof v,"%.1f%% / %.1f%%",br_shader_rate(r->hits,r->misses),
                     br_shader_rate(r->previous_hits,r->previous_misses));
        else strcpy(v,"No matching sample");
        br_metric_line(y,"Shader hit rate",v,TEXT); y+=line;
    } else {
        br_metric_line(y,"Comparison","No matching sample",MUTED); y+=line;
    }
    wrapped_title(GAME_MENU_X,y+12,"Compare the same scene twice. Read times include decompression. Native graphics may bypass the translation pack.",DETAIL_TEXT,GAME_MENU_WIDTH);
}
static void br_draw_run(const Browser *b,const Entry *game) {
    const BrRun *r=&b->last_run;
    char s[128],v[64];
    game_menu_page("Last Direct run",display_name(game),MENU_ICON_CPU);
    snprintf(s,sizeof s,"%u min %02u s",r->seconds/60,r->seconds%60);
    game_menu_context(r->state==BR_RUN_FAULT?"Runtime fault":r->state==BR_RUN_END?
                      "Exit observed":"Last checkpoint",r->state==BR_RUN_FAULT?GOLD:TEAL,s);
    if (b->show_stream) { br_draw_stream(r); return; }
    int y=menu_section(GAME_MENU_BODY_Y,"POWER PROFILE");
    const unsigned line=GAME_MENU_ROW_STEP-22;
    snprintf(s,sizeof s,"%s  ·  %s",br_profiles[r->profile],r->power&BR_RUN_CHARGING?"Charging":r->display==1?"Handheld":r->display==2?"Docked":"Display unknown");
    br_metric_line(y,"Profile",s,TEXT); y+=line;
    if (r->host) snprintf(s,sizeof s,"%016llX%s",(unsigned long long)r->host,r->host==b->host_program_id?"  ·  Current":"");
    else strcpy(s,"Unknown");
    br_metric_line(y,"Host",s,TEXT); y+=line;
    if (r->requested) snprintf(s,sizeof s,"%u FPS",r->requested);
    else strcpy(s,"No fixed limit");
    if (r->render) snprintf(s+strlen(s),sizeof s-strlen(s),"  ·  %up unconfirmed",r->render);
    br_metric_line(y,"Requested",s,TEXT); y+=line;
    const bool restart=r->power&BR_RUN_RESTART;
    br_metric_line(y,"Restart required",restart?"Yes  ·  Startup settings":"No",restart?GOLD:TEXT); y+=line;
    y=menu_section(y+GAME_MENU_GROUP_GAP,"OBSERVED");
    if (r->active>1) snprintf(s,sizeof s,"%u FPS",r->active-1);
    else strcpy(s,r->active?"No fixed limit":"Unconfirmed");
    if (r->hz) snprintf(s+strlen(s),sizeof s-strlen(s),"  ·  %u Hz%s",r->hz,r->vrr?" VRR":"");
    else snprintf(s+strlen(s),sizeof s-strlen(s),"  ·  Hz unconfirmed");
    const bool uneven=r->requested==40 && !r->vrr && r->hz%40;
    br_metric_line(y,"Active limiter",s,uneven?GOLD:TEXT); y+=line;
    if (r->size) snprintf(s,sizeof s,"%u × %u",r->size>>16,r->size&65535);
    else strcpy(s,"Not observed");
    br_metric_line(y,"Output surface",s,TEXT); y+=line;
    if (r->limit_kib) snprintf(s,sizeof s,"%u / %u MiB",(r->peak_kib+1023)/1024,(r->limit_kib+1023)/1024);
    else strcpy(s,"Not available");
    br_metric_line(y,"Graphics peak / limit",s,TEXT); y+=line;
    unsigned p95=r->timing&65535;
    if (p95) snprintf(v,sizeof v,"%u%s ms  ·  %u slow",p95,p95==256?"+":"",r->timing>>16);
    else strcpy(v,"No recent samples");
    br_metric_line(y,"Frame interval P95",v,TEAL); y+=line;
    if (r->classic) {
        static const char *const status[]={"Off or not observed","No GPU timer","Cooldown","Measuring","Native","Upscaling","Unavailable","Sharpening"};
        unsigned code=r->fsr&255,load=r->fsr>>8;
        snprintf(s,sizeof s,"%s",code<8 ? status[code] : "Unknown");
        if (load) snprintf(s+strlen(s),sizeof s-strlen(s),"  ·  %u%% frame budget",load);
        br_metric_line(y,"FSR 1",s,code==5 || code==7 ? TEAL : TEXT); y+=line;
    }
    y=menu_section(y+GAME_MENU_GROUP_GAP,"RECOMMENDATION");
    wrapped_title(GAME_MENU_X,y,br_tips[br_suggest(b)],DETAIL_TEXT,GAME_MENU_WIDTH);
    const char *note="Last 10 s of presentation calls. Slow intervals exceed twice the median. Output size may differ from internal resolution.";
    if (r->requested==40) {
        note=!r->hz ? "40 FPS requested. Display rate unconfirmed. The limiter does not measure actual FPS." :
            r->vrr ? "Variable refresh reported. Frame spacing at 40 FPS depends on the game and display." :
            uneven ? "40 FPS does not divide evenly into this display rate. Try 30 FPS or 60 FPS." :
            "This display rate supports even spacing at 40 FPS. The limiter does not measure actual FPS.";
    } else if (r->render) note="Internal resolution unconfirmed. The output surface shows the presentation buffer only.";
    wrapped_title(GAME_MENU_X,y+78,note,DETAIL_TEXT,GAME_MENU_WIDTH);
}
