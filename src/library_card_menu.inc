// SPDX-License-Identifier: GPL-2.0-only
#include "library_list.h"
#include "folder_art.h"
static BrFolderPage folder_page;
// One browser owns this catalog. Only the UI updates it. The art worker gets
// a copied directory and title and publishes a result, never a UI pointer.
static BrCards br_cards;
static BrCardView card_view;
static BrLibraryPrefs card_prefs;
enum { PREF_LAYOUT, PREF_REMEMBER, PREF_THEME, PREF_SOUNDS, PREF_REGION, PREF_QUALITY, PREF_COUNT };
enum { CARD_MAIN, CARD_VIEWS, CARD_GROUPS, CARD_PREFERENCES, CARD_ARRANGE, CARD_UNGROUP };
enum { CARD_LIST_ROWS=9 };
static const char *card_view_name(void) {
    if (card_view.type<BR_SEARCH) return br_section_label(card_view.type);
    if (card_view.type!=BR_GROUP || !card_view.scope) return card_view.query;
    static char label[80];
    snprintf(label,sizeof label,"%s  /  %.47s",br_section_label(card_view.scope),card_view.query);
    return label;
}
static struct {
    Thread thread;
    BrArtRequest request;
    BrArtBatch batch;
    unsigned last_examined;
    char summary[160];
    bool running;
    unsigned row, page, group_count, previous_row, scope;
    BrLibraryPrefs draft;
    BrCardOrder order;
    bool reset_order,from_library;
    const char *groups[BR_MAX_CARDS];
    BrGroupCount counts[BR_MAX_CARDS];
    const char *status;
} card_tools;
#ifdef BR_POINTER_UI
static bool card_group_confirming(void) { return card_tools.page==CARD_UNGROUP; }
#endif
static void card_controls(void) {
    if (card_tools.page==CARD_UNGROUP) {
        shortcut(shortcut(64,"B","Keep collection"),"A","Remove collection");
        return;
    }
    if (card_tools.running) { shortcut(64,"B","Cancel"); return; }
    if (card_tools.page==CARD_ARRANGE) {
        int next=shortcut(64,"A",card_tools.reset_order ? "Restore order" : "Save order");
        next=shortcut(next,"B","Cancel");
        shortcut(next,"Y",card_tools.reset_order ? "Keep editing" :
            card_tools.order.scope ? "Follow All games" : "Automatic order");
        return;
    }
    if (card_tools.page==CARD_PREFERENCES) {
        int next=shortcut(64,"A","Change");
        next=shortcut(next,"B","Save and back");
        shortcut(next,"X","Reset all");
        return;
    }
    bool views=card_tools.page==CARD_VIEWS;
    bool empty=views && card_tools.row>=BR_GROUP && card_tools.row-BR_GROUP<card_tools.group_count &&
        !card_tools.counts[card_tools.row-BR_GROUP].present;
    int next=empty ? 64 : shortcut(64,"A",views ? "Open" : "Select");
    next=shortcut(next,"B",views && card_tools.from_library ? br_section_label(card_view.type) : "Back");
    if (card_tools.page==CARD_VIEWS && card_tools.row>=BR_GROUP) {
        shortcut(shortcut(next,"X","Rename"),"Y","Remove collection");
    }
    if (card_tools.page==CARD_MAIN) {
        if (card_view.type<=BR_SWITCH2) next=shortcut(next,"X","Move card");
        shortcut(next,"Y","Library settings");
    }
}

enum { CARD_VIEW, CARD_FAVORITE, CARD_COLLECTION, CARD_NAME, CARD_ORIGINAL, CARD_BY_TITLE, CARD_BY_CODE, CARD_LOCAL, CARD_RESET, CARD_MISSING, CARD_ROWS };
static unsigned card_row_count(void) {
    if (card_tools.page==CARD_UNGROUP) return 0;
    if (card_tools.page==CARD_PREFERENCES) return PREF_COUNT;
    if (card_tools.page==CARD_ARRANGE) return (unsigned)card_tools.order.count;
    return card_tools.page==CARD_MAIN ? CARD_ROWS :
        (card_tools.page==CARD_VIEWS ? BR_GROUP : 2)+card_tools.group_count;
}

#include "library_shelf.inc"

static void draw_card_list(const Entry *game) {
    if (card_tools.page==CARD_UNGROUP) {
        unsigned index=card_tools.row-BR_GROUP;
        game_menu_page("Remove collection?",card_tools.groups[index],MENU_ICON_FOLDER_OPEN);
        int y=GAME_MENU_CONTEXT_Y;
        text(GAME_MENU_X,y,"All games will stay in your library.",TEXT,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
        text(GAME_MENU_X,y+42,"Saves, covers and favorites will stay in place.",MUTED,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
        if (card_tools.counts[index].present!=card_tools.counts[index].total)
            text(GAME_MENU_X,y+100,"Unavailable games will also leave this collection.",GOLD,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
        return;
    }
    if (card_tools.page==CARD_VIEWS) { draw_card_shelf(); return; }
    BrCards *groups=br_loaded_folders(&br_cards,card_tools.scope);
    BrCard current=groups ? br_card_get(groups,game ? game->title_id : 0) : (BrCard){0};
    char caption[64];
    snprintf(caption,sizeof caption,"Collection  /  %s",br_section_label(card_tools.scope));
    game_menu_page(caption,game ? display_name(game) : "SD card",MENU_ICON_FOLDER_OPEN);
    const char *extras[]={"New collection","Remove from collection"};
    int y=GAME_MENU_CONTEXT_Y;
    const unsigned start=card_tools.row/CARD_LIST_ROWS*CARD_LIST_ROWS, count=card_row_count();
    for (unsigned i=start;i<count && i<start+CARD_LIST_ROWS;i++,y+=GAME_MENU_ROW_STEP) {
#ifdef BR_POINTER_UI
        br_bind(&hit_map,GAME_MENU_X,y,GAME_MENU_WIDTH,GAME_MENU_ROW_HEIGHT,BR_HIT_ROW,i);
#endif
        char members[88];
        if (i>=2) card_group_detail(members,i-2);
        const char *label=i>=2 ? card_tools.groups[i-2] : extras[i];
        const char *detail=i>=2 ? members : i==0 ? "Create and assign" : "Keep the game in the library";
        bool chosen=i>=2 && !strcmp(current.collection,label);
        menu_row_status(y,label,detail,i==card_tools.row,false,i==1 ? MENU_ICON_X :
            MENU_ICON_FOLDER_OPEN,true,chosen ? "Current" : NULL,TEAL);
    }
    char info[112];
    snprintf(info,sizeof info,"%u / %u   ·   Other views, game files and saves stay unchanged.",card_tools.row+1,count);
    text(GAME_MENU_X,y+16,card_tools.status ? card_tools.status : info,card_tools.status ? GOLD : MUTED,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
}

static void draw_card_preferences(void) {
    static const char *const regions[]={"Automatic","United States","United Kingdom","Japan","France","Germany",
        "Spain","Italy","Korea","Portugal","Russia","China"};
    static const char *const sizes[]={"Standard","Medium","High"};
    _Static_assert(sizeof regions/sizeof *regions==BR_ART_REGIONS,"region names");
    _Static_assert(sizeof sizes/sizeof *sizes==BR_ART_QUALITIES,"cover size names");
    const BrLibraryPrefs p=card_tools.draft;
    static const char *const layouts[]={"Default layout","Favorites layout","Switch 1 layout",
        "Switch 2 layout","Search results layout","Collections layout"};
    _Static_assert(sizeof layouts/sizeof *layouts==BR_GROUP+1,"library views");
    const unsigned view=card_view.type<=BR_GROUP ? card_view.type : BR_ALL;
    game_menu_page("Library settings",view==BR_SEARCH ? "Search results" : card_view_name(),MENU_ICON_SETTINGS_2);
    int y=menu_section(GAME_MENU_CONTEXT_Y,"DISPLAY");
    for (unsigned i=0;i<PREF_COUNT;i++,y+=GAME_MENU_ROW_STEP) {
        if (i==PREF_REGION) y=menu_section(y+12,"COVER DOWNLOADS");
#ifdef BR_POINTER_UI
        br_bind(&hit_map,GAME_MENU_X,y,GAME_MENU_WIDTH,GAME_MENU_ROW_HEIGHT,BR_HIT_ROW,i);
#endif
        if (i==PREF_LAYOUT) {
            bool inherit=view && br_layout_override(&p,view)==BR_INHERIT;
            const char *value=br_list_for_view(&p,view) ? (inherit ? "Default · List" : "List") :
                (inherit ? "Default · Grid" : "Grid");
            const char *hint=view==BR_ALL ? "All games and views set to Default" :
                view==BR_GROUP ? "Applies to all collections" : "Applies to this view only";
            menu_row_status(y,layouts[view],hint,i==card_tools.row,false,MENU_ICON_LIST_CHECKS,false,value,TEAL);
            continue;
        }
        if (i==PREF_REMEMBER) {
            menu_row_status(y,"Remember view","Reopen the last filter or collection  ·  Excludes searches",
                i==card_tools.row,false,MENU_ICON_FOLDER_OPEN,false,p.remember ? "On" : "Off",p.remember ? TEAL : MUTED);
            continue;
        }
        if (i==PREF_THEME) {
            menu_row_status(y,"Theme","Colors for the library and menus",i==card_tools.row,false,
                MENU_ICON_MONITOR,false,br_library_theme(p.theme)->name,TEAL);
            continue;
        }
        if (i==PREF_SOUNDS) {
            static const char *const levels[BR_SOUND_LEVELS]={"Off","Low","Medium","High"};
            const char *hint="Move, select and go back";
#ifndef IZ_PREVIEW
            if (menu_audio.failed && p.sounds) hint="Audio unavailable. Switch off and on to retry.";
#endif
            menu_row_status(y,"Menu sounds",hint,i==card_tools.row,false,MENU_ICON_VOLUME_2,
                false,levels[p.sounds],p.sounds ? TEAL : MUTED);
            continue;
        }
        bool region=i==PREF_REGION;
        menu_row_status(y,region ? "Preferred region" : "Image quality",
            region ? "Try this region first, then other regions" : "Try smaller images if needed  ·  Up to 1 MiB",
            i==card_tools.row,false,region ? MENU_ICON_FILE_SEARCH : MENU_ICON_DOWNLOAD,false,
            region ? regions[p.region] : sizes[p.quality],TEAL);
    }
    text(GAME_MENU_X,y+16,card_tools.row==PREF_THEME ? "Preview with Left or Right. Press B to keep this theme." :
        card_tools.row==PREF_SOUNDS ? "Use Left or Right to hear the level. Game audio stays unchanged." :
        "Adjust with Left or Right. Existing covers stay in place.",MUTED,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
}

static void draw_card_tools(const Entry *game) {
    if (card_tools.page==CARD_PREFERENCES) { draw_card_preferences(); return; }
    if (card_tools.page) { draw_card_list(game); return; }
    game_menu_page("Library",game ? display_name(game) : "SD card",MENU_ICON_LIST_CHECKS);
    int y=GAME_MENU_CONTEXT_Y;
    const bool ready=game && game->title_id && *br_cards.dir;
    const char *unavailable=game && game->title_id ? "Check the cards folder on your SD card." : "Select a game with a known title ID.";
    char local[88];
    snprintf(local,sizeof local,"cards/%016llX.jpg or .png  ·  Up to 1 MiB",(unsigned long long)(game ? game->title_id : 0));
    BrCard row=br_card_get(&br_cards,game ? game->title_id : 0);
    const char *labels[]={"Show games","Favorite","Collection","Rename card","Original name","Look up cover","Enter GameTDB code","Import cover from SD","Original cover","Download missing covers"};
    unsigned scope=br_folder_scope(card_view);
    BrCards *groups=br_loaded_folders(&br_cards,scope);
    BrCard folder=groups ? br_card_get(groups,row.id) : (BrCard){0};
    char membership[96];
    snprintf(membership,sizeof membership,"%s  ·  %s",br_section_label(scope),
        !groups ? "Unavailable" : *folder.collection ? folder.collection : "None");
    const char *details[]={card_view_name(),row.favorite ? "On" : "Off",membership,game ? display_name(game) : "",game && game->title[0] ? game->title : "Use the game file name",
        "GameTDB  ·  Match the original game title", "GameTDB  ·  Five letters or digits",local,"Use the image supplied with the game","GameTDB  ·  Current view  ·  Keep existing covers"};
    const IzMenuIcon icons[]={MENU_ICON_LIST_CHECKS,MENU_ICON_CHECK,MENU_ICON_FOLDER_OPEN,MENU_ICON_SETTINGS_2,MENU_ICON_ROTATE_CCW,MENU_ICON_DOWNLOAD,MENU_ICON_FILE_SEARCH,
        MENU_ICON_FOLDER_OPEN,MENU_ICON_ROTATE_CCW,MENU_ICON_DOWNLOAD};
    for (unsigned i=0;i<CARD_ROWS;i++,y+=GAME_MENU_ROW_STEP) {
        if (i==CARD_VIEW) y=menu_section(y,"LIBRARY");
        if (i==CARD_BY_TITLE) y=menu_section(y+12,"COVER");
#ifdef BR_POINTER_UI
        br_bind(&hit_map,GAME_MENU_X,y,GAME_MENU_WIDTH,GAME_MENU_ROW_HEIGHT,BR_HIT_ROW,i);
#endif
        if (i==CARD_FAVORITE)
            menu_row_status(y,labels[i],"Show a gold bookmark on this card",card_tools.row==i,false,icons[i],
                false,details[i],row.favorite ? GOLD : MUTED);
        else game_menu_icon_row(y,labels[i],details[i],card_tools.row==i,false,icons[i]);
    }
    const char *status=card_tools.running ? (atomic_load(&card_tools.request.cancel) ? "Canceling..." :
        card_tools.request.local ? "Reading SD cover..." : "Contacting GameTDB...") :
        card_tools.status ? card_tools.status :
        card_tools.row==CARD_MISSING ? "Only missing covers in this view. Press B to stop." :
        ready && card_tools.row==CARD_COLLECTION ? "Choose a folder for this view. Other views keep their own folders." :
        ready ? "Applies to this title only. Game files and saves stay in place." : unavailable;
    char progress[140];
    if (card_tools.running && card_tools.request.batch && !atomic_load(&card_tools.request.cancel)) {
        const BrArtBatch *job=card_tools.request.batch;
        snprintf(progress,sizeof progress,"Checking %u / %u   ·   Saved %u   ·   B  Cancel",
                 atomic_load(&job->examined),job->count,atomic_load(&job->saved));
        status=progress;
    }
    text(GAME_MENU_X,y+6,status,ready ? TEAL : GOLD,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
}
