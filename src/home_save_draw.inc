// SPDX-License-Identifier: GPL-2.0-only
static void draw_home_copy(const Browser *b) {
    const int x=GAME_MENU_X, w=GAME_MENU_WIDTH, y=GAME_MENU_BODY_Y;
    const BrHomeSave *job=&home_ui.job;
    char line[128];
    game_menu_page("Copy from HOME",display_name(&b->options_game),MENU_ICON_SAVE);
    snprintf(line,sizeof line,"Installed game  ·  %016llX",(unsigned long long)home_ui.game.title);
    text(x,GAME_MENU_CONTEXT_Y,line,TEAL,PANEL,FOOTER_TEXT,w);
    if (home_ui.screen==HOME_REVIEW) {
        int row=menu_section(y,"Source");
        game_menu_icon_row_with_action(row,"System save",(home_ui.game.title>>56)==4 ?
            "All user profiles and shared device data" : "User profiles only. Shared data stays on the console.",
            false,false,MENU_ICON_SAVE,false);
        row=menu_section(row+GAME_MENU_ROW_STEP+GAME_MENU_SECTION_GAP,"Destination");
        game_menu_icon_row_with_action(row,"New LayeredFS slot","First unused number on the microSD card",false,false,MENU_ICON_SAVE,false);
        wrapped_title(x,row+GAME_MENU_ROW_STEP+48,"Close the game before copying. The system save, existing slots and launch settings will stay unchanged.",BODY_TEXT,w);
        return;
    }
    if (home_ui.screen==HOME_RUNNING) {
        const char *phase=home_ui.phase==BR_HOME_COPY ? "Copying to microSD" :
            home_ui.phase==BR_HOME_VERIFY ? "Comparing files with HOME" :
            home_ui.phase==BR_HOME_COMMIT ? "Finishing the new slot" : "Checking saves and free space";
        text(x,y+24,atomic_load(&job->stop) ? "Canceling…" : phase,TEXT,PANEL,BODY_TEXT,w);
        if (home_ui.phase==BR_HOME_COPY || home_ui.phase==BR_HOME_VERIFY) {
            unsigned width=w*home_ui.percent/100;
            rect(x,y+92,w,10,OUTLINE);
            if (width) rect(x,y+92,width,10,TEAL);
            snprintf(line,sizeof line,"%u%%  ·  %.2f MiB",home_ui.percent,(double)atomic_load(&job->total)/1048576.0);
            text(x,y+126,line,TEAL,PANEL,FOOTER_TEXT,w);
        }
        text(x,y+225,"Keep the microSD card inserted.",MUTED,PANEL,FOOTER_TEXT,w);
        return;
    }
    if (home_ui.result==IZ_SAVE_BACKUP_DONE) {
        snprintf(line,sizeof line,"LayeredFS slot %u  ·  Copy verified",job->slot);
        text(x,y+22,line,TEAL,PANEL,BODY_TEXT,w);
        snprintf(line,sizeof line,"%u user profile%s%s",job->accounts,job->accounts==1 ? "" : "s",
                 job->device ? "  ·  Shared device data" : "");
        text(x,y+86,line,TEXT,PANEL,FOOTER_TEXT,w);
        wrapped_title(x,y+160,"Your active slot is unchanged. Open the new slot to review it or make it active for LayeredFS.",BODY_TEXT,w);
    } else if (home_ui.result==IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED) {
        snprintf(line,sizeof line,"Check LayeredFS slot %u",job->slot);
        text(x,y+22,line,GOLD,PANEL,BODY_TEXT,w);
        wrapped_title(x,y+110,"The copy was created, but the card did not confirm the final write. Check the slot before trying again.",BODY_TEXT,w);
    } else {
        text(x,y+22,"No new slot",GOLD,PANEL,BODY_TEXT,w);
        wrapped_title(x,y+110,home_ui.result==IZ_SAVE_BACKUP_EMPTY ?
            "No supported HOME saves found for this game." : job->error,BODY_TEXT,w);
    }
}
