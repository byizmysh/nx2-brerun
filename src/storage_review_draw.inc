// SPDX-License-Identifier: GPL-2.0-only
static void br_review_draw(const Browser *b) {
    const BrFileReview *list=b->storage_review;
    game_menu_page("File review",display_name(&b->options_game),MENU_ICON_FILES);
    char position[64],hint[128];
    snprintf(position,sizeof position,"%u / %u",list->count?list->cursor+1:0,list->count);
    static const char *const sort[]={"Library order","Largest first","Newest first","Name A–Z"};
    snprintf(hint,sizeof hint,"%s  ·  %u archives  ·  %u pending%s",sort[list->sort],list->archive_count,
             list->count-list->archive_count,list->incomplete ? "  ·  Partial" : "");
    game_menu_context(hint,list->incomplete?GOLD:TEAL,position);
    static const char *const labels[]={"Game image","Update","DLC","Transfer in Games","Pending in Games"};
    unsigned first=list->cursor/BR_FILE_PAGE*BR_FILE_PAGE;
    menu_page_track(first,BR_FILE_PAGE,list->count);
    int y=GAME_MENU_BODY_Y;
    if (!list->count) {
        wrapped_title(GAME_MENU_X,y,list->incomplete ? "Some files could not be checked. Refresh to retry." :
            "No indexed archives for this game or unfinished jobs in SD:/Games.",BODY_TEXT,GAME_MENU_WIDTH);
        return;
    }
    for (unsigned i=first;i<first+BR_FILE_PAGE && i<list->count;i++,y+=GAME_MENU_ROW_STEP) {
#ifdef BR_POINTER_UI
        br_bind(&hit_map,GAME_MENU_X,y,GAME_MENU_WIDTH,GAME_MENU_ROW_HEIGHT,BR_HIT_ROW,i);
#endif
        unsigned id=br_review_index(list,i);
        const BrStorageItem *r=&list->rows[id];
        const char *leaf=strrchr(r->path,'/');
        char size[48],line[128];
        bytes_label(size,sizeof size,r->bytes);
        struct tm utc;
        char date[20]="";
        if (r->modified>0 && gmtime_r(&r->modified,&utc)) strftime(date,sizeof date,"%Y-%m-%d",&utc);
        const bool pick=id+1==list->first_pick || id+1==list->second_pick;
        const char *note=pick ? (list->pair==BR_PAIR_MATCH ? "Verified copy" :
            list->pair==BR_PAIR_OTHER ? "No verified match" : "Selected") :
            r->incomplete?"Partial size":r->shared?"Shared image":r->split?"Split image":
            r->same_name?"Same name":r->possible_copy?"Possible copy":"";
        snprintf(line,sizeof line,"%s%s%s%s%s",labels[r->kind],*date?"  ·  ":"",date,*note?"  ·  ":"",note);
        menu_row_status(y,leaf?leaf+1:r->path,line,i==list->cursor,false,
            r->kind>=BR_SOURCE_TRANSFER?MENU_ICON_DOWNLOAD:MENU_ICON_FILES,false,
            size,pick && list->pair==BR_PAIR_MATCH ? TEAL : *note ? GOLD : TEAL);
    }
    const BrStorageItem *selected=&list->rows[br_review_index(list,list->cursor)];
    // Anchor the detail block even on a short final page.
    y=menu_section(GAME_MENU_BODY_Y+BR_FILE_PAGE*GAME_MENU_ROW_STEP+GAME_MENU_GROUP_GAP,"LOCATION");
    char path[524];
    snprintf(path,sizeof path,"SD:/%s",!strncmp(selected->path,"sdmc:/",6)?selected->path+6:selected->path);
    menu_message(GAME_MENU_X,y,GAME_MENU_WIDTH,2,path,TEXT);
    const char *info=list->pair==BR_PAIR_MATCH ?
        "Both files matched byte for byte. To remove an eligible copy, go back to SD card storage and open Duplicates." :
        list->pair==BR_PAIR_OTHER ? "No match confirmed. The files differ or could not be read. Neither was changed." :
        list->first_pick ? "Pick another single archive of the same type to compare. B clears your selection." :
        selected->kind>=BR_SOURCE_TRANSFER ? "Pending files may belong to any game. Open Transfers to resume an upload." :
        "Dates show file changes in UTC. Equal names or sizes do not prove a match. Choose two single files to compare.";
    menu_message(GAME_MENU_X,y+2*36+GAME_MENU_GROUP_GAP,GAME_MENU_WIDTH,3,info,MUTED);
}
