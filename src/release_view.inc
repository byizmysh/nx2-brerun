// SPDX-License-Identifier: GPL-2.0-only
static void draw_updates(void) {
    const BrReleaseRequest *r=&release_ui.request;
    char detail[112];
    game_menu_page("BreRun updates","Running " IZ_NUP_VERSION,MENU_ICON_DOWNLOAD);
    int y=GAME_MENU_BODY_Y,x=GAME_MENU_X;
    if (release_ui.installed) {
        snprintf(detail,sizeof detail,"Version %s is ready. Close and reopen BreRun.",r->offer.version);
        game_menu_icon_row_with_action(y,"Update installed",detail,true,false,MENU_ICON_CHECK,false);
        text(x,y+100,"Previous version saved in the application folder.",MUTED,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
        text(x,y+140,"nx2-brerun.nro.previous-" IZ_NUP_VERSION,TEAL,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
        return;
    }
    if (release_ui.running) {
        const char *label=release_ui.phase>=BR_SWITCHING?"Installing update":
            atomic_load(&r->cancel)?"Canceling...":r->task==BR_QUERY || r->task==BR_PREVIEW?"Checking GitHub":
            release_ui.phase==BR_DOWNLOADING?"Downloading BreRun":
            release_ui.phase==BR_WRITING?"Copying update":"Checking the NRO";
        if (release_ui.phase>=BR_SWITCHING) snprintf(detail,sizeof detail,"Keep the console on until verification finishes.");
        else if (r->task==BR_QUERY || r->task==BR_PREVIEW)
            snprintf(detail,sizeof detail,"%s",r->task==BR_QUERY?"Looking up the latest stable version":"Looking for preview builds");
        else if (r->task==BR_FETCH && release_ui.phase==BR_DOWNLOADING)
            snprintf(detail,sizeof detail,"%llu of %.1f MiB",(unsigned long long)release_ui.mib,(double)r->offer.bytes/1048576.);
        else snprintf(detail,sizeof detail,"%llu MiB processed",(unsigned long long)release_ui.mib);
        game_menu_icon_row_with_action(y,label,detail,true,false,MENU_ICON_DOWNLOAD,false);
        if (r->task==BR_FETCH && release_ui.phase==BR_DOWNLOADING && r->offer.bytes) {
            uint64_t bytes=atomic_load(&r->done);
            int filled=bytes>=r->offer.bytes?GAME_MENU_WIDTH:(int)(bytes*GAME_MENU_WIDTH/r->offer.bytes);
            rect(x,y+88,GAME_MENU_WIDTH,7,OUTLINE);
            if (filled) rect(x,y+88,filled,7,TEAL);
        }
        return;
    }
    if (release_ui.confirm) {
        char label[80];
        snprintf(label,sizeof label,"%s BreRun %s?",release_ui.row==1?"Install":"Download and install",r->offer.version);
        snprintf(detail,sizeof detail,"%.1f MiB   ·   %s",(double)r->offer.bytes/1048576.,
            release_ui.row==1?"NRO and SHA-256 verified":"GitHub   ·   SHA-256 will be checked");
        game_menu_icon_row_with_action(y,label,detail,true,false,MENU_ICON_CHECK,false);
        text(x,y+100,"The current NRO will be kept as a backup.",MUTED,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
        text(x,y+140,"Your games, settings and saves stay in place.",MUTED,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
        if (release_ui.row==2) text(x,y+206,"Preview build   ·   Some features may be unstable.",GOLD,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
        return;
    }
    game_menu_icon_row(y,"Stable release","Check for an official update on GitHub",release_ui.row==0,false,MENU_ICON_DOWNLOAD);
    game_menu_icon_row(y+GAME_MENU_ROW_STEP,"Install from microSD","Check a local package before installing",release_ui.row==1,false,MENU_ICON_HARD_DRIVE);
    experimental_row(y+2*GAME_MENU_ROW_STEP,"Preview builds","Check for early releases on GitHub",release_ui.row==2,MENU_ICON_FLASK_CONICAL);
    y+=3*GAME_MENU_ROW_STEP+42;
    if (release_ui.row==1) {
        text(x,y,"Use the NRO and SHA256SUMS from the same trusted release.",MUTED,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
        text(x,y+40,"SD:/switch/nx2-brerun/updates/",TEAL,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
    } else if (!release_ui.message[0]) {
        text(x,y,"You will see the version and download size before installing.",MUTED,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
        text(x,y+40,"github.com/byizmysh/nx2-brerun",TEAL,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
    }
    if (release_ui.message[0]) text(x,y+(release_ui.row==1?122:0),release_ui.message,TEXT,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
}
