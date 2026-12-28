// SPDX-License-Identifier: GPL-2.0-only
static void card_group_detail(char detail[88],unsigned index) {
    BrGroupCount c=card_tools.counts[index];
    if (c.present<c.total)
        snprintf(detail,88,card_tools.scope ? "%u in view  ·  %u outside view" : "%u in library  ·  %u unavailable",
            c.present,c.total-c.present);
    else snprintf(detail,88,"%u game%s",c.total,c.total==1 ? "" : "s");
}

static void draw_card_shelf(void) {
    static const char *const labels[]={"All games","Favorites","Switch 1","Switch 2","Recent","Search"};
    static const char *const hints[]={"Clear the current filter","Bookmarked games",
        "Original Switch games","Includes Switch 2 Edition","Latest launch attempts","Name, file or title ID"};
    static const IzMenuIcon icons[]={MENU_ICON_FILES,MENU_ICON_CHECK,MENU_ICON_GAMEPAD_2,
        MENU_ICON_GAMEPAD_2,MENU_ICON_ROTATE_CCW,MENU_ICON_FILE_SEARCH};
    _Static_assert(sizeof labels/sizeof *labels==BR_GROUP,"filter titles");
    const unsigned at=card_tools.row, count=card_row_count();
    const unsigned first=at/BR_SHELF_SIZE*BR_SHELF_SIZE;
    enum { W=412,H=184,GAP=16,WIDTH_USED=BR_SHELF_COLS*W+(BR_SHELF_COLS-1)*GAP,LEFT=(WIDTH-WIDTH_USED)/2 };
    const char *subtitle=at<=BR_SWITCH2 ?
        (card_tools.status_filter==BR_READY ? "No missing files or known host mismatch. Launch is not guaranteed." :
         card_tools.status_filter==BR_ATTENTION ? "Incomplete files, missing ExeFS or a Switch 2 host requirement." :
         "Any status  ·  Press Y to filter by readiness, then A to open.") :
        at>=BR_GROUP ? card_tools.groups[at-BR_GROUP] :
        at==BR_RECENT ? "Recent includes launch attempts, even if a game did not start." :
        card_view.type==BR_SEARCH && at==BR_SEARCH ? card_view.query : "Choose a view or open a collection";
    char heading[72];
    snprintf(heading,sizeof heading,"Show games  /  %s",br_section_label(card_tools.scope));
    menu_page_frame(LEFT,WIDTH_USED,heading,subtitle,MENU_ICON_LIST_CHECKS);
    for (unsigned i=first;i<count && i<first+BR_SHELF_SIZE;i++) {
        const int x=LEFT+(i-first)%BR_SHELF_COLS*(W+GAP);
        const int y=GAME_MENU_CONTEXT_Y+16+(i-first)/BR_SHELF_COLS*(H+GAP);
        const bool active=at==i, group=i>=BR_GROUP;
        char members[88];
        if (group) card_group_detail(members,i-BR_GROUP);
        const char *title=group ? card_tools.groups[i-BR_GROUP] : labels[i];
        const char *detail=group ? members :
            i<=BR_SWITCH2 && card_tools.status_filter ? br_status_label(card_tools.status_filter) : hints[i];
        const bool current=group ? card_view.type==BR_GROUP && card_view.scope==card_tools.scope && !strcmp(card_view.query,title) :
            (i<=BR_SWITCH2 && card_tools.status_filter ? card_view.type==card_tools.status_filter && card_view.scope==i :
             card_view.type==i);
        const IzMenuIcon icon=group ? MENU_ICON_FOLDER_OPEN : icons[i];
        const unsigned color=i==BR_FAVORITES ? GOLD : i==BR_SWITCH1 ? SWITCH1_INK :
            i==BR_SWITCH2 ? SWITCH2_INK : menu_icon_color(icon);
        unsigned fill=active ? ACTIVE_CARD : CARD;
        rounded_panel(x,y,W,H,16,active ? TEAL : OUTLINE,active ? TEAL : OUTLINE);
        int inset=active ? 3 : 1;
        rounded_panel(x+inset,y+inset,W-inset*2,H-inset*2,16-inset,fill,fill);
        const BrFolderTile *tile=&folder_page.tiles[i-first];
        if (group && card_tools.scope==folder_page.scope && tile->image.pixels && !strcmp(tile->name,title))
            cover_pixels(x+22,y+10,72,72,&tile->image);
        else {
            unsigned badge=menu_icon_badge(color,active);
            rounded_panel(x+22,y+20,56,56,14,badge,badge);
            menu_icon(x+26,y+24,icon,48,color);
        }
        if (current) text(x+W-113,y+33,"Current",TEAL,fill,DETAIL_TEXT,99);
        text(x+22,y+93,title,active ? TEAL : TEXT,fill,BODY_TEXT,W-44);
        text(x+22,y+133,detail,MUTED,fill,DETAIL_TEXT,W-44);
#ifdef BR_POINTER_UI
        br_bind(&hit_map,x,y,W,H,BR_HIT_ROW,i);
#endif
    }
    char info[176];
    if (count>BR_SHELF_SIZE)
        snprintf(info,sizeof info,"Page %u / %u    ·    L / R  Change page",first/BR_SHELF_SIZE+1,(count-1)/BR_SHELF_SIZE+1);
    else if (!card_tools.group_count) strcpy(info,"Add games to a collection from Library  ·  Collection.");
    else snprintf(info,sizeof info,"%u collection%s",card_tools.group_count,card_tools.group_count==1 ? "" : "s");
    char stem[48];
    if (at>=BR_GROUP && br_folder_stem(stem,subtitle)) {
        const size_t n=strlen(info);
        const char separator[]="    ·    ";
        const char *subdir=br_folder_subdir(card_tools.scope);
        snprintf(info+n,sizeof info-n,"%sArt  cards/folders/%s%s.png or .jpg",separator,subdir ? subdir : "",stem);
        if (!card_tools.status && text_width(info,FOOTER_TEXT)>WIDTH_USED) {
            text(LEFT,900,info+n+sizeof separator-1,MUTED,PANEL,FOOTER_TEXT,WIDTH_USED);
            info[n]=0;
        }
    }
    text(LEFT,860,card_tools.status ? card_tools.status : info,card_tools.status ? GOLD : MUTED,PANEL,FOOTER_TEXT,WIDTH_USED);
}
