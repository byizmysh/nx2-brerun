// SPDX-License-Identifier: GPL-2.0-only
#ifdef BR_DAV_UI
#include "home_save_dav_draw.inc"
#endif
static void draw_home_copy(const Browser *b) {
#ifdef BR_DAV_UI
    if (home_ui.screen==HOME_DAV || home_ui.dav_action) { draw_home_dav(b); return; }
#endif
    const int x=GAME_MENU_X, w=GAME_MENU_WIDTH, y=GAME_MENU_BODY_Y;
    const BrHomeSave *job=&home_ui.job;
    char line[128];
    if (home_ui.bulk) {
        game_menu_page("Back up all saves","Game library",MENU_ICON_SAVE);
        text(x,GAME_MENU_CONTEXT_Y,"Direct backups and LayeredFS exports",TEAL,PANEL,FOOTER_TEXT,w);
        if (home_ui.screen==HOME_RUNNING) {
            snprintf(line,sizeof line,"%s  ·  %u%%",home_ui.reviewing ? "Checking saved data" : "Verifying backups",home_ui.percent);
            text(x,y+24,line,TEXT,PANEL,BODY_TEXT,w);
            rect(x,y+92,w,10,OUTLINE);
            if (home_ui.percent) rect(x,y+92,w*home_ui.percent/100,10,TEAL);
            text(x,y+146,atomic_load(&job->stop) ? "Stopping after the current slot…" : "Keep the microSD card inserted.",MUTED,PANEL,FOOTER_TEXT,w);
            return;
        }
        const BrBackupBatch *batch=&home_ui.batch;
        if (home_ui.screen==HOME_REVIEW) {
            snprintf(line,sizeof line,"%zu Direct  ·  %zu LayeredFS  ·  %.2f MiB",batch->direct,batch->count-batch->direct,(double)batch->bytes/1048576.);
            game_menu_icon_row_with_action(y,"New or changed saves",line,false,false,MENU_ICON_SAVE,false);
            snprintf(line,sizeof line,"%zu matching backups already verified",batch->skipped);
            game_menu_icon_row_with_action(y+GAME_MENU_ROW_STEP,"Skip existing copies",line,false,false,MENU_ICON_COPY,false);
            menu_message(x,y+2*GAME_MENU_ROW_STEP+GAME_MENU_SECTION_GAP,w,6,"Copies current library slots. Direct copies go to each game's backups/direct folder. LayeredFS copies go to SD:/BreRun/exports. Run again to resume.",TEXT);
        } else {
            snprintf(line,sizeof line,"%zu copied  ·  %zu already backed up",batch->written,batch->skipped);
            text(x,y+24,line,home_ui.result==IZ_SAVE_BACKUP_ERROR ? GOLD : TEAL,PANEL,BODY_TEXT,w);
            menu_message(x,y+110,w,6,home_ui.result==IZ_SAVE_BACKUP_ERROR ? (job->error ? job->error : "Could not finish the backup.") :
                home_ui.result==IZ_SAVE_BACKUP_EMPTY ? "No new or changed saves found." :
                "Backup complete. Use Direct backups to restore Direct saves. For LayeredFS, highlight Saved data and press ZR.",TEXT);
        }
        return;
    }
    // The import worker can replace the entire folder until it is joined.
    bool direct=home_ui.from_sd && home_ui.screen!=HOME_RUNNING && home_ui.folder.direct;
    const char *route=home_ui.screen==HOME_RUNNING ? "SD folder" : direct ? "Direct" : "LayeredFS";
    const char *title=home_ui.from_sd ? "Import SD folder" : "Copy from HOME";
#if defined(__SWITCH__) || defined(BR_SAVE_ZIP)
    if (home_ui.downloading) title=home_ui.usb_share ? "Share save via USB-C" : "Share save over Wi-Fi";
#endif
    game_menu_page(title,display_name(&b->options_game),MENU_ICON_SAVE);
    snprintf(line,sizeof line,"%s  ·  %016llX",home_ui.from_sd ? route : "Installed game",(unsigned long long)home_ui.game.title);
    text(x,GAME_MENU_CONTEXT_Y,line,TEAL,PANEL,FOOTER_TEXT,w);
#if defined(__SWITCH__) || defined(BR_SAVE_ZIP)
    if (home_ui.downloading && home_ui.usb_share) {
        const char *message=atomic_load(&job->stop) ? "Closing USB…" :
            !home_ui.http_state ? "Preparing verified ZIP on microSD…" :
            home_ui.http_state==1 ? "Copy the ZIP to your computer" :
            home_ui.http_state==2 ? "ZIP sent. Check the file on your computer." :
            "Wait for the copy to finish on your computer.";
        text(x,y+24,message,TEXT,PANEL,BODY_TEXT,w);
        if (home_ui.http_state) {
            text(x,y+92,home_ui.http.url,TEAL,PANEL,FOOTER_TEXT,w);
            menu_message(x,y+184,w,6,"Connect a USB-C data cable and open the MTP device. Only this export is shared. Press B after copying to close USB and remove the temporary ZIP.",TEXT);
        }
        return;
    }
    if (home_ui.downloading) {
        const char *message=atomic_load(&job->stop) ? "Closing link…" : !home_ui.http_state ?
            "Opening link…" : home_ui.http_state==2 ? "Sending ZIP…" : "Open on the same trusted Wi-Fi network";
        text(x,y+24,message,TEXT,PANEL,BODY_TEXT,w);
        if (home_ui.http_state==1) {
            text(x,y+92,home_ui.http.url,TEAL,PANEL,BODY_TEXT,w);
            menu_message(x,y+184,w,6,"The link works once and expires after two minutes. Only this verified export is shared. Keep this screen open until the download finishes.",TEXT);
        }
        return;
    }
#endif
    if (home_ui.screen==HOME_REVIEW && home_ui.from_sd) {
        const IzSaveFolder *f=&home_ui.folder;
        char label[96];
        int row=menu_section(y,"Source");
        snprintf(label,sizeof label,"%s %u of %u  ·  %.2f MiB",f->external ? "External save" : "BreRun export",
                 f->index+1,f->count,(double)f->bytes/1048576.);
        game_menu_icon_row_with_action(row,label,f->leaf,true,false,MENU_ICON_SAVE,false);
        row+=GAME_MENU_ROW_STEP;
        if (direct) game_menu_icon_row_with_action(row,"Direct save","One shared save folder",false,false,MENU_ICON_SAVE,false);
        else if (f->profiles) {
            snprintf(label,sizeof label,"Profile %u of %u%s",home_ui.user+1,f->profiles,f->device ? "  ·  Shared data included" : "");
            game_menu_icon_row_with_action(row,label,f->users[home_ui.user],false,false,MENU_ICON_SAVE,false);
        } else game_menu_icon_row_with_action(row,"Shared device data","No user profiles",false,false,MENU_ICON_SAVE,false);
        row=menu_section(row+GAME_MENU_ROW_STEP+GAME_MENU_GROUP_GAP,"Destination");
        snprintf(label,sizeof label,"%s slot %u",route,f->slot);
        game_menu_icon_row_with_action(row,f->slot ? label : "No free destination",
            f->slot ? "Unused slot on microSD" : direct ? "Direct backup kept on SD" : "ZIP download is still available",false,false,MENU_ICON_SAVE,false);
#if defined(__SWITCH__) || defined(BR_SAVE_ZIP)
        if (home_ui.http_note) {
            menu_message(x,row+GAME_MENU_ROW_STEP+GAME_MENU_SECTION_GAP,w,6,home_ui.http_note,TEXT);
            return;
        }
#endif
        if (!f->slot) return;
        menu_message(x,row+GAME_MENU_ROW_STEP+GAME_MENU_SECTION_GAP,w,6,f->external ?
            "Check the game and source. Only the folder name identifies this game. The original and the active slot will stay unchanged." :
            "All profiles will be copied and verified. The original export and active slot will stay unchanged.",TEXT);
        return;
    }
    if (home_ui.screen==HOME_REVIEW) {
        int row=menu_section(y,"Source");
        game_menu_icon_row_with_action(row,"System save",(home_ui.game.title>>56)==4 ?
            "All user profiles and shared device data" : "User profiles only. Shared data stays on the console.",
            false,false,MENU_ICON_SAVE,false);
        row=menu_section(row+GAME_MENU_ROW_STEP+GAME_MENU_GROUP_GAP,"Destination");
        game_menu_icon_row_with_action(row,"New LayeredFS slot","First unused number on the microSD card",false,false,MENU_ICON_SAVE,false);
        menu_message(x,row+GAME_MENU_ROW_STEP+GAME_MENU_SECTION_GAP,w,6,"Close the game before copying. The system save, existing slots and launch settings will stay unchanged.",TEXT);
        return;
    }
    if (home_ui.screen==HOME_RUNNING) {
        const char *phase=home_ui.phase==BR_HOME_COPY ? "Copying to microSD" :
            home_ui.phase==BR_HOME_VERIFY ? (home_ui.from_sd ? "Verifying the copy" : "Comparing files with HOME") :
            home_ui.phase==BR_HOME_COMMIT ? "Finishing the new slot" : "Checking saves and free space";
        text(x,y+24,atomic_load(&job->stop) ? "Canceling…" : phase,TEXT,PANEL,BODY_TEXT,w);
        if (!home_ui.from_sd && (home_ui.phase==BR_HOME_COPY || home_ui.phase==BR_HOME_VERIFY)) {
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
        snprintf(line,sizeof line,"%s slot %u  ·  Copy verified",route,job->slot);
        text(x,y+22,line,TEAL,PANEL,BODY_TEXT,w);
        if (direct) strcpy(line,"Direct save folder");
        else snprintf(line,sizeof line,"%u user profile%s%s",job->accounts,job->accounts==1 ? "" : "s",
                 job->device ? "  ·  Shared device data" : "");
        text(x,y+86,line,TEXT,PANEL,FOOTER_TEXT,w);
        menu_message(x,y+160,w,6,"Your active slot is unchanged. Open the new slot to review it or make it active.",TEXT);
    } else if (home_ui.result==IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED) {
        snprintf(line,sizeof line,"Check %s slot %u",route,job->slot);
        text(x,y+22,line,GOLD,PANEL,BODY_TEXT,w);
        menu_message(x,y+110,w,6,"The copy was created, but the card did not confirm the final write. Check the slot before trying again.",TEXT);
    } else {
        text(x,y+22,"No new slot",GOLD,PANEL,BODY_TEXT,w);
        menu_message(x,y+110,w,6,home_ui.result==IZ_SAVE_BACKUP_EMPTY ?
            "No supported HOME saves found for this game." : job->error ? job->error : "Could not complete the copy.",TEXT);
    }
}
