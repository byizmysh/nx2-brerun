// Both groups use the same row, label widths, focus indicator and switch.
static void content_switch(int y, unsigned index, IzMenuIcon icon, const char *label,
                           const char *detail, bool value, bool locked) {
    game_toggle_row(y,content_menu.cursor==index && !content_menu.manage,icon,label,detail,value,locked);
}

static unsigned content_first(unsigned index,unsigned count,unsigned page) {
    if (count<=page || index<page) return 0;
    return index<count ? index-page+1 : count-page;
}

static const char *content_copy(unsigned group,unsigned index) {
    if (group>=content_menu.patches.count) return NULL;
    for (unsigned i=0;i<content_menu.files.count;++i)
        if ((content_menu.members[group] & (UINT64_C(1)<<i)) && index--==0)
            return content_menu.files.rows[i].path;
    return NULL;
}

static const char *content_format(const char *path) {
    switch (iz_archive_kind(path,NULL)) {
        case IZ_ARCHIVE_NSP: return "NSP";
        case IZ_ARCHIVE_NSZ: return "NSZ";
        default: return "Prepared";
    }
}

static void draw_copy_action(int y,unsigned i) {
    char detail[112]="Choose a file to remove. The other copies will stay on the card.";
    if (i<content_menu.patches.count && content_menu.copies[i]==2) {
        unsigned extra=content_extra_copy(i);
        const char *keep=content_copy(i,1-extra), *remove=content_copy(i,extra);
        if (keep && remove && iz_archive_kind(keep,NULL)!=iz_archive_kind(remove,NULL))
            snprintf(detail,sizeof detail,"Keep %s   ·   Review %s for removal",content_format(keep),content_format(remove));
    }
    game_menu_icon_row(y,"Manage copies",detail,content_menu.manage && content_menu.cursor==i,false,MENU_ICON_COPY);
}

// Reserve the extra action row when paging a long add-on list.
static unsigned dlc_end(unsigned n,unsigned start,unsigned count,unsigned room) {
    unsigned i=start;
    for (;i<count;++i) {
        unsigned rows=content_has_copies(n+i) ? 2 : 1;
        if (rows>room) break;
        room-=rows;
    }
    return i;
}

static void draw_remove_content(const Entry *game) {
    const ContentRemoval *r=&content_menu.removal;
    const int x=GAME_MENU_X,w=GAME_MENU_WIDTH;
    game_menu_page(r->count>1 ? "Remove one copy?" : r->patch ? "Delete update file?" : "Delete DLC?",display_name(game),MENU_ICON_TRASH);
    char title[144],subtitle[128],size[48],path[512];
    const char *leaf=strrchr(r->path,'/');
    const char *type=content_format(r->path);
    const char *keep=r->patch && r->count==2 ? content_copy(content_menu.cursor,1-r->index) : NULL;
    bytes_label(size,sizeof size,r->bytes+r->prepared_bytes);
    if (keep) {
        snprintf(title,sizeof title,"Remove %s   ·   %s",type,size);
        const size_t start=br_display_copy(subtitle,sizeof subtitle,r->active ? "Currently selected   ·   " : "");
        br_display_copy(subtitle+start,sizeof subtitle-start,leaf ? leaf+1 : r->path);
        text(x,GAME_MENU_CONTEXT_Y,"Update files",TEAL,PANEL,FOOTER_TEXT,w);
        game_menu_icon_row_with_action(GAME_MENU_BODY_Y,title,subtitle,true,true,MENU_ICON_TRASH,false);
        snprintf(title,sizeof title,"Keep %s",content_format(keep));
        const char *name=strrchr(keep,'/');
        game_menu_icon_row_with_action(GAME_MENU_BODY_Y+GAME_MENU_ROW_STEP,title,name ? name+1 : keep,false,false,MENU_ICON_CHECK,false);
        text(x,432,"File to remove",MUTED,PANEL,FOOTER_TEXT,w);
        wrapped_title(x,476,r->path,DETAIL_TEXT,w);
        wrapped_title(x,628,r->active ?
            "This is the active update file. Removing it may change which version runs." :
            "The other copy, base game, saves and mods will stay on the card.",BODY_TEXT,w);
        text(x,777,r->parts>1 ? "All numbered parts will be removed. This cannot be undone." :
             "Deletion cannot be undone.",GOLD,PANEL,FOOTER_TEXT,w);
        return;
    }
    if (r->patch) snprintf(title,sizeof title,"Update   ·   Revision %u%s",(unsigned)r->id,r->active ? "   ·   Active" : "");
    else snprintf(title,sizeof title,"DLC   ·   %016llX",(unsigned long long)r->id);
    snprintf(subtitle,sizeof subtitle,"%s   ·   %s%s",type,size,r->parts>1 ? "   ·   All numbered parts" : "");
    if (r->count>1) snprintf(path,sizeof path,"Choose one file   ·   %u of %u",r->index+1,r->count);
    else strcpy(path,"Selected content");
    text(x,GAME_MENU_CONTEXT_Y,path,TEAL,PANEL,FOOTER_TEXT,w);
    game_menu_icon_row_with_action(GAME_MENU_BODY_Y,title,subtitle,true,false,
        r->patch ? MENU_ICON_DOWNLOAD : MENU_ICON_PUZZLE,false);
    if (leaf) {
        wrapped_title(x,407,leaf+1,DETAIL_TEXT,w);
        snprintf(path,sizeof path,"%.*s",(int)(leaf-r->path),r->path);
        text(x,475,path,MUTED,PANEL,DETAIL_TEXT,w);
    } else text(x,407,"Prepared add-on on microSD",TEXT,PANEL,FOOTER_TEXT,w);
    wrapped_title(x,565,r->count>1 ? "Only this copy will be deleted. Other copies will stay on the card." :
        r->patch ? "BreRun will use the next enabled update or the base game." :
        r->prepared && leaf ? "This deletes both the add-on package and its prepared copy." :
        "This removes the selected add-on from this game.",BODY_TEXT,w);
    text(x,664,"The base game, saves and mods will stay on the card.",MUTED,PANEL,FOOTER_TEXT,w);
    text(x,777,"Deletion cannot be undone.",GOLD,PANEL,FOOTER_TEXT,w);
}

static void draw_switch_content(const Browser *b,const Entry *current) {
    if (content_menu.action==CONTENT_CONFIRM) { draw_remove_content(current); return; }
    const IzUpdateList *updates=&content_menu.patches;
    const IzDlcList *dlc=&content_menu.list;
    const unsigned cursor=content_menu.cursor, n=updates->count;
    const bool locked=!content_menu.unlocked;
    const int x=GAME_MENU_X, width=GAME_MENU_WIDTH;
    game_menu_page("Updates & DLC",display_name(current),MENU_ICON_DOWNLOAD);
    char label[160], detail[192], section[128], size[64]="";
    const unsigned first=content_first(cursor<n ? cursor : (updates->active ? updates->active-1 : 0),n,3);
    section[0]=0;
    if (n>3) snprintf(section,sizeof section,"%u–%u / %u",first+1,first+3,n);
    game_menu_context("Game update",TEAL,section);
    int y=GAME_MENU_BODY_Y;
    unsigned room=8-(n>3 ? 3 : n ? n : 1);
    for (unsigned i=first;i<n && i<first+3;++i) {
        const IzUpdateRow *row=updates->rows+i;
        const ContentVersion *v=content_menu.versions+i;
        const char *file=strrchr(row->path,'/');
        file=file ? file+1 : row->path;
        if (v->display[0]) snprintf(label,sizeof label,"Version %s",v->display);
        else if (v->version) snprintf(label,sizeof label,"Revision %u",v->version);
        else snprintf(label,sizeof label,"%.150s",file);
        if (content_menu.copies[i]>1) {
            size_t end=strlen(label);
            snprintf(label+end,sizeof label-end,"   ·   %u copies",content_menu.copies[i]);
        }
        if (row->incomplete) strcpy(detail,"Missing first part");
        else if (updates->active==i+1 && v->version) {
            if (b->switch_update_bytes) bytes_label(size,sizeof size,b->switch_update_bytes);
            snprintf(detail,sizeof detail,"Selected   ·   Revision %u%s%s   ·   %s",v->version,
                     *size ? "   ·   " : "",size,b->switch_update_imported ? "Prepared" : "Next launch");
        } else if (!v->version) strcpy(detail,"Could not verify this update");
        else snprintf(detail,sizeof detail,"%s   ·   %.150s",row->enabled ? "Standby" : "Disabled",file);
        content_switch(y,i,MENU_ICON_DOWNLOAD,label,detail,row->enabled,false);
        y+=GAME_MENU_ROW_STEP;
        if (content_has_copies(i)) {
            draw_copy_action(y,i);
            y+=GAME_MENU_ROW_STEP;
            --room;
        }
    }
    if (!n) {
        if (b->switch_update_embedded) {
            snprintf(label,sizeof label,"Included in XCI%s%s",*b->switch_update_display_version ? "   ·   " : "",
                     b->switch_update_display_version);
            game_menu_icon_row_with_action(y,label,"This update is part of the cartridge image",false,false,MENU_ICON_DOWNLOAD,false);
        } else {
            game_menu_icon_row_with_action(y,"Base game only","No separate update found",false,false,MENU_ICON_DOWNLOAD,false);
        }
        y+=GAME_MENU_ROW_STEP;
    }
    y+=GAME_MENU_GROUP_GAP;
    const unsigned total=dlc->count+content_menu.direct;
    unsigned start=0, end=dlc_end(n,0,total,room);
    if (cursor>=n && cursor-n<total) {
        while (cursor-n>=end) end=dlc_end(n,++start,total,room);
    }
    const char *caption=locked && total ? "DLC   ·   Enable a game update to use add-ons" : "DLC";
    int room_for_caption=width;
    if (start || end<total) {
        snprintf(section,sizeof section,"%u–%u / %u",start+1,end,total);
        int w=text_width(section,FOOTER_TEXT);
        text(GAME_MENU_END-w,y,section,MUTED,PANEL,FOOTER_TEXT,w);
        room_for_caption-=w+GAME_MENU_PAD;
    }
    text(x,y,caption,locked ? MUTED : TEAL,PANEL,FOOTER_TEXT,room_for_caption);
    y+=GAME_MENU_GROUP_HEIGHT;
    if (!dlc->count && !content_menu.direct) {
        text(x,y+6,"No add-ons found",MUTED,PANEL,BODY_TEXT,width);
        text(x,y+41,"Place tagged NSP or NSZ files beside this game or in .packages.",MUTED,PANEL,DETAIL_TEXT,width);
    }
    for (unsigned i=start;i<end;++i) {
        if (i==dlc->count) {
            content_switch(y,n+i,MENU_ICON_PUZZLE,"Direct loader DLC",
                content_menu.direct_error ? "Could not read the setting. Press X to retry." :
                "Allow matching NSP add-ons beside the game in Direct",content_menu.direct_on,
                locked || content_menu.direct_error);
        } else {
            const IzDlcRow *row=&dlc->rows[i];
            const char *mode=row->duplicate ? "Duplicate packages" :
                row->prepared && row->enabled ? "Prepared" : row->enabled ? "Prepares on first launch" : "Disabled";
            snprintf(detail,sizeof detail,"%s   ·   %016llX",mode,(unsigned long long)row->id);
            content_switch(y,n+i,MENU_ICON_PUZZLE,row->name,detail,row->enabled,locked);
        }
        y+=GAME_MENU_ROW_STEP;
        if (content_has_copies(n+i)) {
            draw_copy_action(y,n+i);
            y+=GAME_MENU_ROW_STEP;
        }
    }
    const int info_y=GAME_MENU_BODY_Y+8*GAME_MENU_ROW_STEP+GAME_MENU_GROUP_GAP+GAME_MENU_GROUP_HEIGHT+GAME_MENU_SECTION_GAP;
    const char *source=NULL;
    if (cursor<n) source=updates->rows[cursor].path;
    else if (cursor-n<dlc->count) source=dlc->rows[cursor-n].source;
    if (source && *source) {
        const char *name=strstr(source,"/.packages/");
        if (!name) name=strrchr(source,'/');
        text(x,info_y,name ? name+1 : source,MUTED,PANEL,DETAIL_TEXT,width);
    }
    const char *error=content_menu.error[0] ? content_menu.error : b->switch_update_error;
    const char *hint=!total && !n ? "Press X after adding an update or DLC." :
        content_menu.manage ? "Review the file before deleting it. The game and your saves will stay on the card." :
        content_has_copies(cursor) ? "Select Manage copies below to remove an extra file." :
        locked ? "DLC choices are saved and will resume with an active update." :
        cursor<n && n>1 ? "One update runs at a time. Use Y to select just this version." :
        "LayeredFS DLC requires a 64-bit game and Service stand-in.";
    if (content_menu.direct && cursor>=n && cursor-n<dlc->count && !content_menu.manage) {
        br_addon_message(&content_menu.last_direct,dlc->game,dlc->rows[cursor-n].id,detail,sizeof detail);
        hint=detail;
    }
    menu_message(x,info_y+GAME_MENU_GROUP_HEIGHT,width,2,*error ? error : hint,*error ? GOLD : MUTED);
}
