// SPDX-License-Identifier: GPL-2.0-only
static void draw_hen_status(void) {
    enum { left=223, w=1474, gap=GAME_MENU_SECTION_GAP, column=(w-gap)/2,
           right=left+column+gap, pad=GAME_MENU_PAD, inner=column-2*pad,
           top=GAME_MENU_CONTEXT_Y, card_h=132, heading=top+card_h+gap,
           first_row=heading+48, step=38, divider=first_row+BR_HEN_ROWS*step+16 };
    const BrHenReport *r=&hen_page.report;
    const LfsSupport *host=&r->live;
    char line[320];
    menu_page_frame(left,w,"kaiHEN status","The running HEN may differ from the package on your microSD card.",MENU_ICON_CPU);
    if (!hen_page.loaded) {
        text(left,GAME_MENU_BODY_Y,hen_page.failed?"Cannot start the check. Press Y to retry.":"Reading HEN status and microSD…",
             hen_page.failed?ALERT_INK:TEAL,PANEL,BODY_TEXT,w);
        return;
    }
    if (hen_pages()>1) {
        snprintf(line,sizeof line,"%u / %u",hen_page.page+1,hen_pages());
        int width=text_width(line,BODY_TEXT);
        text(left+w-width,cap_y(GAME_MENU_TITLE_Y+30,BODY_TEXT),line,TEAL,PANEL,BODY_TEXT,width);
    }
    rounded_panel(left,top,column,card_h,16,CARD,CARD);
    rounded_panel(right,top,column,card_h,16,CARD,CARD);
    snprintf(line,sizeof line,"microSD   ·   %s",r->version[0]?r->version:"Version unavailable");
    text(left+pad,top+16,line,TEXT,CARD,BODY_TEXT,inner);
    text(left+pad,top+54,r->manifest_error?r->manifest_error:r->components,r->manifest_error?GOLD:MUTED,CARD,FOOTER_TEXT,inner);
    text(left+pad,top+88,"Source   ·   kaihen/system.json",MUTED,CARD,FOOTER_TEXT,inner);

    if (host->answered) {
        snprintf(line,sizeof line,"HEN reply   ·   Protocol %d",host->protocol);
        if (host->ready_host_pid) snprintf(line+strlen(line),sizeof line-strlen(line),"   ·   PID %llu",
            (unsigned long long)host->ready_host_pid);
    } else strcpy(line,"HEN   ·   No response");
    text(right+pad,top+16,line,host->answered?TEXT:GOLD,CARD,BODY_TEXT,inner);
    if (host->usable) {
        snprintf(line,sizeof line,"LayeredFS ready   ·   Phase %d",host->phase);
        text(right+pad,top+54,line,TEAL,CARD,FOOTER_TEXT,inner);
        text(right+pad,top+88,host->confirmed_paths?"External RomFS paths confirmed":
            "External paths unconfirmed. Standard staging.",MUTED,CARD,FOOTER_TEXT,inner);
    } else {
        if (host->phase>=0) snprintf(line,sizeof line,"LayeredFS unavailable   ·   Phase %d",host->phase);
        else strcpy(line,"LayeredFS status unavailable");
        text(right+pad,top+54,line,GOLD,CARD,FOOTER_TEXT,inner);
        text(right+pad,top+88,host->why,MUTED,CARD,FOOTER_TEXT,inner);
    }

    text(left,heading,"Shared libraries",TEXT,PANEL,BODY_TEXT,232);
    const bool verifying=hen_page.running && hen_page.verifying;
    unsigned ink=MUTED;
    if (hen_page.failed) { strcpy(line,"Could not start check"); ink=GOLD; }
    else if (verifying) { snprintf(line,sizeof line,"Checking size and SHA-256   ·   %u done",hen_page.completed); ink=TEAL; }
    else if (hen_page.running) strcpy(line,"Refreshing…");
    else if (r->checked) {
        snprintf(line,sizeof line,"%u of %u match size and SHA-256",r->matches,r->libraries);
        ink=r->matches==r->libraries?TEAL:GOLD;
    } else strcpy(line,r->manifest_error?"Manifest unavailable":"Size and SHA-256 not checked");
    int label_width=text_width(line,FOOTER_TEXT);
    if (label_width>column-232) label_width=column-232;
    text(left+column-label_width,heading,line,ink,PANEL,FOOTER_TEXT,label_width);
    rect(left,heading+36,column,1,OUTLINE);
    rect(right,heading+36,column,1,OUTLINE);

    static const char *const status[]={"Not checked","Matches","Missing","Size differs","SHA-256 differs","Read failed"};
    unsigned first=hen_page.page*BR_HEN_ROWS;
    if (r->libraries && first>=r->libraries)
        text(left,first_row,"No more libraries on this page.",MUTED,PANEL,FOOTER_TEXT,column);
    for (unsigned i=0;i<BR_HEN_ROWS && first+i<r->libraries;++i) {
        int y=first_row+step*(int)i;
        const BrHenLibrary *lib=r->lib+first+i;
        const BrHenCheck check=hen_page.running?BR_HEN_UNCHECKED:lib->check;
        text(left,y,lib->name,TEXT,PANEL,FOOTER_TEXT,column-368);
        bytes_label(line,sizeof line,lib->bytes);
        int size_width=text_width(line,FOOTER_TEXT);
        if (size_width>132) size_width=132;
        text(left+column-220-size_width,y,line,MUTED,PANEL,FOOTER_TEXT,size_width);
        text(left+column-196,y,status[check],check==BR_HEN_OK?TEAL:check?GOLD:MUTED,PANEL,FOOTER_TEXT,196);
    }
    if (!r->libraries) text(left,first_row,"Check the package on microSD and refresh.",GOLD,PANEL,FOOTER_TEXT,column);

    snprintf(line,sizeof line,"Plugins on microSD   ·   %u",r->plugins);
    text(right,heading,line,TEXT,PANEL,BODY_TEXT,column);
    text(right,first_row,r->plugin_notice?r->plugin_notice:"File listing only. Running state unknown.",r->plugin_notice?GOLD:MUTED,PANEL,FOOTER_TEXT,column);
    first=hen_page.page*BR_HEN_PLUGIN_ROWS;
    if (r->plugins && first>=r->plugins)
        text(right,first_row+step,"No more plugins on this page.",MUTED,PANEL,FOOTER_TEXT,column);
    for (unsigned i=0;i<BR_HEN_PLUGIN_ROWS && first+i<r->plugins;++i) {
        int y=first_row+step+(GAME_MENU_ROW_STEP+GAME_MENU_ROW_GAP)*(int)i;
        const BrHenPlugin *p=r->plugin+first+i;
        text(right,y,p->name,TEXT,PANEL,FOOTER_TEXT,column);
        text(right,y+GAME_MENU_SECONDARY_Y,p->settings,MUTED,PANEL,DETAIL_TEXT,column);
    }
    if (!r->plugins && !r->plugin_notice)
        text(right,first_row+step,"No modules found in kaihen/plugins.",TEXT,PANEL,FOOTER_TEXT,column);
    rect(left,divider,w,1,OUTLINE);
    text(left,divider+pad,"Launch error guide",TEXT,PANEL,BODY_TEXT,w);
    static const char *const code[]={"2346-0200","2346-0201","2346-0202 / 0203 / 0204","2346-0205"};
    static const char *const help[]={
        "The libraries need a newer HEN. Update kaiHEN and restart.",
        "A required library is missing. Restore the matching SD package.",
        "Library versions do not match this app. Check the package and app versions.",
        "A preload library failed. Check the files in kaihen/preload."
    };
    for (int i=0;i<4;++i) {
        text(left,divider+58+i*31,code[i],TEAL,PANEL,FOOTER_TEXT,320);
        text(left+334,divider+58+i*31,help[i],MUTED,PANEL,FOOTER_TEXT,w-334);
    }
}
