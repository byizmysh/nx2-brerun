// Restore focus by identity, not by an index that can change after a refresh.
static void refresh_content(Browser *b, const char *self) {
    content_menu.action=CONTENT_EDIT;
    content_menu.manage=false;
    IzUpdateList *patches=&content_menu.patches, *files=&content_menu.files;
    IzDlcList *list=&content_menu.list;
    const unsigned cursor=content_menu.cursor;
    const bool direct_selected=content_menu.direct && cursor+1==content_rows();
    char previous[512]="";
    if (cursor<patches->count) strcpy(previous,patches->rows[cursor].path);
    uint64_t previous_id=cursor>=patches->count && cursor<patches->count+list->count ?
        list->rows[cursor-patches->count].id : 0;
    read_switch_content(b);
    content_menu.error[0]=0;
    content_menu.direct=content_menu.direct_error=false;
    memset(&content_menu.last_direct,0,sizeof content_menu.last_direct);
    list->count=0;
    list->game=b->switch_update_title ? b->switch_update_title : b->options_game.title_id;
    if (!iz_archive_updates_for(b->switch_update_source,b->switch_update_member,files))
        strcpy(content_menu.error,"Could not read the update list. Check the SD card and press X.");
    content_menu.cursor=0;
    content_menu.unlocked=(files->active || b->switch_update_embedded) &&
        b->switch_update_version && !b->switch_update_error[0];
    patches->active=patches->count=0;
    int restore=-1;
    for (unsigned i=0;i<files->count;++i) {
        const IzUpdateRow *row=files->rows+i;
        ContentVersion v={0};
        if (!row->incomplete && i==(files->active ? files->active-1 : 0)) {
            if (!b->switch_update_embedded && !b->switch_update_error[0]) {
                v.version=b->switch_update_version;
                strcpy(v.display,b->switch_update_display_version);
            }
        } else if (!row->incomplete) {
            IzSwitchArchivePreview info;
            if (iz_switch1_member_preview(b->switch_update_source,b->switch_keys,files->member,false,true,row->path,&info) &&
                !info.embedded_update && (!list->game || info.title==list->game)) {
                v.version=info.update_version;
                memcpy(v.display,info.update_display_version,sizeof v.display);
            }
        }
        // Never deduplicate on a display label or an unverified filename.
        unsigned group=0;
        while (group<patches->count && (!v.version || content_menu.versions[group].version!=v.version)) ++group;
        if (group==patches->count) {
            ++patches->count;
            content_menu.copies[group]=0;
            content_menu.members[group]=0;
            patches->rows[group]=*row;
            content_menu.versions[group]=v;
        } else if (!patches->rows[group].enabled && row->enabled) patches->rows[group]=*row;
        if (!*content_menu.versions[group].display && *v.display) content_menu.versions[group]=v;
        content_menu.members[group]|=UINT64_C(1)<<i;
        ++content_menu.copies[group];
        if (!strcmp(previous,row->path)) restore=(int)group;
        if (files->active==i+1) patches->active=group+1;
    }
    content_menu.cursor=restore>=0 ? (unsigned)restore : patches->active ? patches->active-1 : 0;
    if (!list->game) {
        const char *leaf=strrchr(b->switch_update_source,'/');
        list->game=iz_archive_title_tag(leaf ? leaf+1 : b->switch_update_source);
    }
    if ((list->game>>56)!=1 || (list->game&0xfff)) return;
    char data[704];
    content_menu.direct=switch1_can_direct(&b->options_game);
    if (!iz_game_data_path(self,list->game,data,sizeof data) ||
        !iz_dlc_scan(list,b->switch_update_source,data)) {
        list->count=0;
        strcpy(content_menu.error,"Could not read the DLC list. Check the SD card and press X.");
    } else if (list->count && content_menu.direct) {
        br_addon_read(data,list->game,&content_menu.last_direct);
    }
    if (content_menu.direct)
        content_menu.direct_error=!iz_read_game_dlc(self,list->game,&content_menu.direct_on);
    if (direct_selected && content_menu.direct) content_menu.cursor=patches->count+list->count;
    for (unsigned i=0;previous_id && i<list->count;++i)
        if (list->rows[i].id==previous_id) content_menu.cursor=patches->count+i;
}

#include "content_remove.inc"

static bool change_content(Browser *b, const char *self) {
    if (content_menu.action!=CONTENT_EDIT) return remove_content(b,self);
    if (!content_can_change()) return false;
    const unsigned cursor=content_menu.cursor, count=content_menu.patches.count;
    const IzDlcList *list=&content_menu.list;
    bool saved=false;
    if (cursor<count) {
        saved=iz_archive_toggle_group(b->switch_update_source,&content_menu.files,content_menu.members[cursor],content_menu.only);
    } else if (cursor-count<list->count) {
        char data[704];
        saved=iz_app_data_prepare(self) && iz_game_data_path(self,list->game,data,sizeof data) &&
            iz_game_layout_prepare(data) && iz_dlc_toggle(list,cursor-count,data);
    } else if (content_menu.direct && !content_menu.direct_error) {
        saved=iz_set_game_dlc(self,list->game,!content_menu.direct_on);
    }
    refresh_content(b,self);
    if (!saved) strcpy(content_menu.error,cursor>=count ? "Could not change DLC. Check the SD card and retry." :
                                                "Could not save this update selection. Check the SD card.");
    return saved;
}
