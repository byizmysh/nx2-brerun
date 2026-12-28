// SPDX-License-Identifier: GPL-2.0-only
static void card_show_groups(Browser *b,unsigned page,unsigned scope) {
    BrCards *groups=br_folder_catalog(&br_cards,scope);
    card_tools.group_count=0;
    if (!groups) {
        card_tools.status="Cannot read this view's collections. Check the SD card.";
        if (page==CARD_GROUPS) return;
    } else {
        card_tools.group_count=br_card_groups(groups,card_tools.groups,BR_MAX_CARDS);
        br_group_counts(&br_cards,groups,card_tools.groups,card_tools.group_count,b->items,b->count,card_tools.counts);
    }
    card_tools.scope=scope;
    card_tools.page=page;
    card_tools.row=0;
    if (page==CARD_VIEWS) {
        card_tools.status_filter=br_dynamic_view(card_view.type) ? card_view.type : 0;
        if (card_tools.status_filter) card_tools.row=card_view.scope;
        else if (card_view.type<BR_GROUP) card_tools.row=card_view.type;
        else if (card_view.scope==scope) for (unsigned i=0;i<card_tools.group_count;i++)
            if (!strcmp(card_tools.groups[i],card_view.query)) card_tools.row=BR_GROUP+i;
    }
}

static void card_submenu(Browser *b,unsigned page) {
    if (page==CARD_VIEWS || page==CARD_GROUPS) {
        card_show_groups(b,page,br_folder_scope(card_view));
        return;
    } else {
        card_tools.group_count=0;
        card_tools.row=card_tools.page==CARD_VIEWS ? CARD_VIEW : CARD_COLLECTION;
    }
    card_tools.page=page;
}

// A deliberate edit can empty a collection or Favorites. Persist the new
// parent only for that edit, never for a rescan with missing media.
static void card_edit_done(Browser *b,uint64_t id) {
    const BrCardView before=card_view;
    card_reselect(b);
    if (b->selected<b->count && b->items[b->selected].title_id!=id) b->dialog=DIALOG_NONE;
    card_tools.status="Saved.";
    const BrCardView *last=&card_prefs.last;
    if (before.type!=card_view.type && before.type==last->type && before.scope==last->scope &&
        !strcmp(before.query,last->query) && !br_remember_view(br_cards.dir,&card_prefs,&card_view)) {
        const char *message="Card saved. Could not update the startup view.";
        if (b->dialog==DIALOG_NONE) notice(b,message);
        else card_tools.status=message;
    }
}

static void card_assign_group(Browser *b,uint64_t id) {
    BrCards *groups=br_loaded_folders(&br_cards,card_tools.scope);
    if (!groups || card_tools.row>=card_tools.group_count+2) return;
    BrCard member=br_card_get(groups,id);
    memset(member.collection,0,sizeof member.collection);
    if (card_tools.row==0) {
        if (!card_text("Name this collection","",member.collection,sizeof member.collection,32)) return;
        for (unsigned i=0;i<card_tools.group_count;i++)
            if (!strcmp(member.collection,card_tools.groups[i])) {
                card_tools.status="That collection exists. Choose it from the list.";
                card_tools.row=i+2;
                return;
            }
    } else if (card_tools.row>1) strcpy(member.collection,card_tools.groups[card_tools.row-2]);
    if (!br_card_put(groups,&member)) {
        card_tools.status="Collection not changed. Check the SD card.";
        return;
    }
    card_submenu(b,CARD_MAIN);
    card_edit_done(b,member.id);
    if (!card_tools.scope) b->shortcuts_refresh_pending=true;
}

static bool card_group_input(Browser *b,u64 keys) {
    const bool remove=card_tools.page==CARD_UNGROUP;
    if (!remove && (card_tools.page!=CARD_VIEWS || card_tools.row<BR_GROUP)) return false;
    if (card_tools.row<BR_GROUP || card_tools.row-BR_GROUP>=card_tools.group_count) {
        card_tools.page=CARD_VIEWS;
        card_tools.row=0;
        return true;
    }
    if (remove) {
        if (keys&HidNpadButton_B) card_tools.page=CARD_VIEWS;
        if (keys!=HidNpadButton_A) return true;
        card_tools.page=CARD_VIEWS;
    } else if (keys==HidNpadButton_Y) {
        card_tools.page=CARD_UNGROUP;
        return true;
    } else if (keys!=HidNpadButton_X) return false;

    const unsigned index=card_tools.row-BR_GROUP;
    const unsigned scope=card_tools.scope;
    BrCards *catalog=br_loaded_folders(&br_cards,scope);
    if (!catalog) return true;
    const char *name=card_tools.groups[index];
    char replacement[sizeof ((BrCard *)0)->collection]={0};
    if (!remove && !card_text("Rename collection",name,replacement,sizeof replacement,32)) return true;
    const bool active=card_view.type==BR_GROUP && card_view.scope==scope && !strcmp(card_view.query,name);
    bool remembered=card_prefs.remember && card_prefs.last.type==BR_GROUP && card_prefs.last.scope==scope && !strcmp(card_prefs.last.query,name);
    BrGroupStatus result=br_group_edit(catalog,name,replacement);
    if (result!=BR_GROUP_SAVED) {
        card_tools.status=result==BR_GROUP_EXISTS ? "That name is already in use." : "Collection not changed. Check the SD card.";
        return true;
    }
    // A successful write replaces the catalog, including the borrowed names.
    if (active) {
        if (remove) card_view=(BrCardView){.type=scope};
        else strcpy(card_view.query,replacement);
        card_reselect(b);
    }
    card_show_groups(b,CARD_VIEWS,scope);
    if (!remove) {
        for (unsigned i=0;i<card_tools.group_count;i++)
            if (!strcmp(card_tools.groups[i],replacement)) card_tools.row=BR_GROUP+i;
    } else if (!active && card_tools.group_count) {
        card_tools.row=BR_GROUP+(index<card_tools.group_count ? index : card_tools.group_count-1);
    }
    card_tools.status=remove ? "Collection removed. Games and saves are unchanged." : "Collection renamed.";
    if (remembered) {
        BrCardView next={.type=remove ? scope : BR_GROUP,.scope=remove ? BR_ALL : scope};
        strcpy(next.query,replacement);
        if (!br_remember_view(br_cards.dir,&card_prefs,&next))
            card_tools.status="Collection changed. Could not update the startup view.";
    }
    return true;
}
