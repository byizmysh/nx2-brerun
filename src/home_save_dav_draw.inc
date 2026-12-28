// SPDX-License-Identifier: GPL-2.0-only
static void draw_home_dav(const Browser *b) {
    const int x=GAME_MENU_X,w=GAME_MENU_WIDTH,y=GAME_MENU_BODY_Y;
    game_menu_page("WebDAV backups",home_ui.dav_auto ? "Direct saves" : display_name(&b->options_game),MENU_ICON_SAVE);
    char line[112];
    if (home_ui.dav_action==DAV_QUEUE) strcpy(line,"Direct backup queue");
    else snprintf(line,sizeof line,"%016llX  ·  Direct queue %s",(unsigned long long)home_ui.game.title,
                  home_ui.dav.automatic ? "on" : "off");
    text(x,GAME_MENU_CONTEXT_Y,line,TEAL,PANEL,FOOTER_TEXT,w);
    const BrSaveDav *dav=&home_ui.dav;
    if (home_ui.screen==HOME_RUNNING) {
        unsigned phase=atomic_load(&dav->phase);
        const char *status=atomic_load(&home_ui.job.stop) ? "Stopping WebDAV…" :
            home_ui.dav_action==DAV_LIST ? "Checking remote backups…" :
            home_ui.dav_action==DAV_FETCH ? (phase ? "Checking the ZIP and export…" : "Downloading to microSD…") :
            phase==2 ? "Comparing the server copy with the ZIP…" :
            phase==1 ? "Sending the backup…" :
            home_ui.dav_action==DAV_QUEUE ? "Checking local Direct backups…" : "Preparing the verified export…";
        text(x,y+24,status,TEXT,PANEL,BODY_TEXT,w);
        wrapped_title(x,y+112,"Keep the microSD card inserted. No active slot is changed.",BODY_TEXT,w);
        return;
    }
    if (!dav->endpoint[0]) {
        int row=menu_section(y,"Setup on microSD");
        game_menu_icon_row_with_action(row,"Create or check the settings file","SD:/BreRun/webdav.cfg",false,false,MENU_ICON_SAVE,false);
        row+=GAME_MENU_ROW_STEP;
        game_menu_icon_row_with_action(row,"Set the HTTPS folder","url=https://server/folder/",false,false,MENU_ICON_COPY,false);
        row=menu_section(row+GAME_MENU_ROW_STEP+GAME_MENU_GROUP_GAP,"Optional sign-in");
        menu_message(x,row,w,3,"Add user= and password= on separate lines. Use a dedicated app password. The file stores it as plain text.",TEXT);
        menu_message(x,row+3*36+GAME_MENU_SECTION_GAP,w,2,"Save the file, then reopen WebDAV.",TEAL);
        return;
    }
    int row=menu_section(y,"HTTPS folder");
    text(x,row+18,dav->endpoint,TEAL,PANEL,FOOTER_TEXT,w);
    row+=GAME_MENU_ROW_STEP+GAME_MENU_GROUP_GAP;
    if (home_dav_can_send()) {
        game_menu_icon_row_with_action(row,"Back up local export",home_ui.folder.leaf,false,false,MENU_ICON_SAVE,false);
        row+=GAME_MENU_ROW_STEP;
    }
    if (dav->count) {
        bool direct=!strncmp(dav->names[dav->index]+17,"dsav-",5);
        snprintf(line,sizeof line,"%s backup %u of %u",direct ? "Direct" : "LayeredFS",dav->index+1,dav->count);
        char leaf[28];
        memcpy(leaf,dav->names[dav->index]+17,27);
        leaf[27]=0;
        if (direct) memcpy(leaf,"slot",4);
        game_menu_icon_row_with_action(row,line,leaf,true,false,MENU_ICON_COPY,false);
    } else game_menu_icon_row_with_action(row,"Browse server","Backups for this game",true,false,MENU_ICON_COPY,false);
    menu_message(x,row+GAME_MENU_ROW_STEP+GAME_MENU_SECTION_GAP,w,5,home_ui.dav_note ? home_ui.dav_note :
        dav->count ? "Download to SD for review. Copying to a free slot needs a separate confirmation." :
        dav->automatic ? "Changed Direct slots are backed up after play. Press ZR to retry the queue." :
        "To back up changed Direct slots after play, set direct_auto=1 in webdav.cfg.",TEXT);
}
