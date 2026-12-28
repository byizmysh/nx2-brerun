static void draw_ips(const Entry *game,bool receiving) {
    if (receiving) {
        game_menu_page("Import IPS via FTP",display_name(game),MENU_ICON_DOWNLOAD);
        text(GAME_MENU_X,GAME_MENU_CONTEXT_Y,"Use an FTP client on your local network",TEAL,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
        int y=GAME_MENU_BODY_Y;
        char url[64],status[128];
        snprintf(url,sizeof url,"%s/ips/",ips_menu.address);
        snprintf(status,sizeof status,"%u complete   ·   %llu KiB received   ·   %u connected",
                 ips_menu.completed,(unsigned long long)(ips_menu.status.received/1024),ips_menu.status.clients);
        rounded_panel(GAME_MENU_X,y,GAME_MENU_WIDTH,140,16,CARD,CARD);
        text(GAME_MENU_X+24,y+18,url,TEXT,CARD,BODY_TEXT,GAME_MENU_WIDTH-48);
        text(GAME_MENU_X+24,y+78,status,MUTED,CARD,FOOTER_TEXT,GAME_MENU_WIDTH-48);
        y+=140+GAME_MENU_SECTION_GAP;
        text(GAME_MENU_X,y,ips_menu.status.transferring?"Receiving a patch…":ips_menu.completed?"Ready to import":"Waiting for files",TEAL,PANEL,BODY_TEXT,GAME_MENU_WIDTH);
        wrapped_title(GAME_MENU_X,y+58,"Upload .ips or .ips32 files with their Build ID names, or .pchtxt files. Use separate folders for patches with the same name.",DETAIL_TEXT,GAME_MENU_WIDTH);
        wrapped_title(GAME_MENU_X,y+190,"No PIN required. Press B when finished. Only complete files are checked and imported. New patches start off.",DETAIL_TEXT,GAME_MENU_WIDTH);
        return;
    }
    if (ips_menu.linking) {
        const int item=(int)ips_menu.cursor-IPS_IMPORT_ROWS;
        game_menu_page("Follow a RomFS mod", iz_ips_name(item), MENU_ICON_CPU);
        const unsigned total=ips_menu.packs+1, first=content_first(ips_menu.which,total,8);
        const char *linked=iz_ips_linked(item);
        text(GAME_MENU_X,GAME_MENU_CONTEXT_Y,"Direct only   ·   Changes take effect next launch",
             TEAL,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
        int y=GAME_MENU_BODY_Y;
        for(unsigned j=first;j<total && j<first+8;++j,y+=GAME_MENU_ROW_STEP) {
            const char *name=j ? iz_ips_pack(j-1) : NULL;
            game_menu_icon_row(y, j ? name : *linked ? "Unlink and turn patch off" : "Keep independent",
                !j ? "Manage this patch separately" : !strcmp(name,linked) ? "Currently linked" :
                "Use only while this mod is on",j==ips_menu.which,false,MENU_ICON_CPU);
        }
        text(GAME_MENU_X,770,"Toggle the mod in Mods to control its linked patches.",MUTED,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
        return;
    }
    const bool browse=ips_menu.browsing;
    const unsigned cursor=ips_menu.cursor, count=ips_menu.count+(browse?0:IPS_IMPORT_ROWS);
    game_menu_page(browse?"Import IPS from SD":"IPS patches",display_name(game),MENU_ICON_CPU);
    unsigned applied=0, matched=0, known=0;
    if(!browse) for(unsigned i=0;i<ips_menu.count;++i) {
        const IzIpsResult result=iz_ips_result((int)i);
        known+=result!=IZ_IPS_UNKNOWN;
        applied+=result==IZ_IPS_APPLIED;
        matched+=result==IZ_IPS_MATCHED;
    }
    char summary[112]="Direct   ·   Switches apply on the next launch";
    if(matched)
        snprintf(summary,sizeof summary,"Last Direct launch   ·   %u applied   ·   %u already matched",applied,matched);
    else if(known)
        snprintf(summary,sizeof summary,"Last Direct launch   ·   %u applied",applied);
    text(GAME_MENU_X,GAME_MENU_CONTEXT_Y,browse?ips_menu.folder:summary,TEAL,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
    int y=GAME_MENU_BODY_Y;
    const unsigned first=content_first(cursor,count,8);
    for(unsigned j=first;j<count && j<first+8;++j,y+=GAME_MENU_ROW_STEP) {
        if(browse) {
            bool folder=false;
            const char *name=iz_ips_source((int)j,&folder);
            game_menu_icon_row(y,name?name:"",folder?"Open folder":"Import a disabled copy",j==cursor,false,
                               folder?MENU_ICON_FOLDER_OPEN:MENU_ICON_DOWNLOAD);
        } else if(!j) {
            game_menu_icon_row(y,"Import from SD card","IPS, IPS32 or IPSwitch (.pchtxt)",cursor==0,false,MENU_ICON_DOWNLOAD);
        } else if(j==1) {
            game_menu_icon_row(y,"Import via FTP","Receive patches for this game from an FTP client",cursor==1,false,MENU_ICON_DOWNLOAD);
        } else if(j==2) {
            experimental_row(y,"USB-C (MTP)","Receive patches for this game from a computer",cursor==2,MENU_ICON_HARD_DRIVE);
        } else {
            const int i=(int)j-IPS_IMPORT_ROWS;
            char info[112];
            const bool on=iz_ips_on(i);
            const char *status=on?"Run Direct to verify":"Off";
            unsigned color=on?GOLD:MUTED;
            switch(iz_ips_result(i)) {
                case IZ_IPS_APPLIED: status="Applied last run"; color=0x8cdfae; break;
                case IZ_IPS_MATCHED: status="Already matched"; color=TEAL; break;
                case IZ_IPS_WRONG_BUILD: status="Different build last run"; break;
                case IZ_IPS_OFF: status="Off last run"; break;
                default: break;
            }
            snprintf(info,sizeof info,"%s   ·   Build ID %.16s",status,iz_ips_build(i));
            const char *linked=iz_ips_linked(i);
            if (*linked) snprintf(info,sizeof info,"%s   ·   %s   ·   %s",status,on?"Follows":"Waiting for",linked);
            game_toggle_detail(y,j==cursor,MENU_ICON_CPU,iz_ips_name(i),info,on,false,color);
        }
    }
    const char *help=browse?(count?"Open a folder or choose a patch file.":"No folders or compatible patches here."):
        count==IPS_IMPORT_ROWS?"Import a patch for this game. The original file stays in place.":"On / Off sets the next Direct launch. Results refer to the last run.";
    if(!browse && cursor>=IPS_IMPORT_ROWS && cursor<count) {
        const IzIpsResult result=iz_ips_result((int)cursor-IPS_IMPORT_ROWS);
        if (*iz_ips_linked((int)cursor-IPS_IMPORT_ROWS)) help="Controlled by Mods. Press Y to change or remove the link.";
        else if(result==IZ_IPS_MATCHED) help="The game already had these values. No changes were needed.";
        if(result==IZ_IPS_WRONG_BUILD) help="The last Direct launch loaded a different build. Check the game update.";
    }
    text(GAME_MENU_X,770,*ips_menu.message?ips_menu.message:help,ips_menu.failed?GOLD:MUTED,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
    if(count>8) {
        char position[40];snprintf(position,sizeof position,"%u / %u",cursor+1,count);
        text(GAME_MENU_X,811,position,TEAL,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
    }
}
