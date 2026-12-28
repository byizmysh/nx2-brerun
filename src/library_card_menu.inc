// SPDX-License-Identifier: GPL-2.0-only
#include "library_list.h"
#include "folder_art.h"
static BrFolderPage folder_page;
// One browser owns this catalog. Only the UI updates it. The art worker gets
// a copied directory and title and publishes a result, never a UI pointer.
static BrCards br_cards;
static BrCardView card_view;
static BrLibraryPrefs card_prefs;
static unsigned br_tv_ui,br_style_target;
static int br_info_text(int scale) {
#ifdef BR_READING_FONT
    if (card_prefs.large[br_tv_ui]) return BR_READING_FONT;
#endif
    return scale;
}
static int br_spacing(void) {
    unsigned mode=card_prefs.gap[br_tv_ui];
    return mode==1 ? -6 : mode==2 ? 10 : 0;
}
enum { PREF_LAYOUT, PREF_REMEMBER, PREF_THEME, PREF_SOUNDS, PREF_SCREEN, PREF_TEXT, PREF_SPACING, PREF_REGION, PREF_QUALITY, PREF_COUNT };
enum { CARD_MAIN, CARD_VIEWS, CARD_GROUPS, CARD_PREFERENCES, CARD_ARRANGE, CARD_UNGROUP, CARD_COVERS };
enum { CARD_LIST_ROWS=9 };
static const char *card_view_name(void) {
    if (br_dynamic_view(card_view.type)) {
        if (!card_view.scope) return br_status_label(card_view.type);
        static char filter[64];
        snprintf(filter,sizeof filter,"%s · %s",br_section_label(card_view.scope),br_status_label(card_view.type));
        return filter;
    }
    if (card_view.type==BR_RECENT) return "Recent launch attempts";
    if (card_view.type<BR_SEARCH) return br_section_label(card_view.type);
    if (card_view.type!=BR_GROUP || !card_view.scope) return card_view.query;
    static char label[80];
    snprintf(label,sizeof label,"%s  /  %.47s",br_section_label(card_view.scope),card_view.query);
    return label;
}
static struct {
    Thread thread;
    BrArtRequest request;
    BrArtPicker picker;
    BrArtBatch batch;
    unsigned last_examined;
    char summary[160];
    bool running;
    unsigned row, page, group_count, previous_row, scope, status_filter;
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
    if (card_tools.page==CARD_COVERS) {
        const BrArtPicker *p=&card_tools.picker;
        int next=shortcut(64,"B","Back");
        if (p->count) next=shortcut(next,"A",p->data ? "Apply cover" : p->files[card_tools.row].folder ? "Open" : "Preview");
        if (p->data && p->wide) shortcut(next,"Y","Focus background");
        if (!p->data) {
            next=shortcut(next,"X","USB-C (MTP)");
            if (p->count>CARD_LIST_ROWS) shortcut(next,"L/R","Page");
        }
        return;
    }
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
    if (views && card_tools.row<=BR_SWITCH2) shortcut(next,"Y","Change status");
    if (card_tools.page==CARD_VIEWS && card_tools.row>=BR_GROUP) {
        shortcut(shortcut(next,"X","Rename"),"Y","Remove collection");
    }
    if (card_tools.page==CARD_MAIN) {
        if (card_view.type<=BR_SWITCH2) next=shortcut(next,"X","Move card");
        next=shortcut(next,"R","Search");
        shortcut(next,"Y","Library settings");
    }
}

enum { CARD_VIEW, CARD_FAVORITE, CARD_COLLECTION, CARD_NAME, CARD_ORIGINAL, CARD_BY_TITLE, CARD_BY_CODE, CARD_LOCAL, CARD_RESET, CARD_MISSING, CARD_ROWS };
static unsigned card_row_count(void) {
    if (card_tools.page==CARD_COVERS) return card_tools.running || card_tools.picker.data ? 0 : card_tools.picker.count;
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

static void draw_card_preferences(bool gallery) {
    static const char *const regions[]={"Automatic","United States","United Kingdom","Japan","France","Germany",
        "Spain","Italy","Korea","Portugal","Russia","China"};
    static const char *const sizes[]={"Standard","Medium","High"};
    _Static_assert(sizeof regions/sizeof *regions==BR_ART_REGIONS,"region names");
    _Static_assert(sizeof sizes/sizeof *sizes==BR_ART_QUALITIES,"cover size names");
    const BrLibraryPrefs p=card_tools.draft;
    static const char *const layouts[]={"Default layout","Favorites layout","Switch 1 layout",
        "Switch 2 layout","Recent layout","Search results layout","Collections layout"};
    _Static_assert(sizeof layouts/sizeof *layouts==BR_GROUP+1,"library views");
    const unsigned view=card_view.type<=BR_GROUP ? card_view.type : BR_ALL;
    game_menu_page("Library settings",view==BR_SEARCH ? "Search results" : card_view_name(),MENU_ICON_SETTINGS_2);
    int y=menu_section(GAME_MENU_CONTEXT_Y,"DISPLAY");
    for (unsigned i=0;i<PREF_COUNT;i++,y+=GAME_MENU_ROW_STEP) {
        if (i==PREF_REGION) y=menu_section(y+GAME_MENU_GROUP_GAP,"COVER DOWNLOADS");
#ifdef BR_POINTER_UI
        br_bind(&hit_map,GAME_MENU_X,y,GAME_MENU_WIDTH,GAME_MENU_ROW_HEIGHT,BR_HIT_ROW,i);
#endif
        if (i==PREF_LAYOUT) {
            bool inherit=view && br_layout_override(&p,view)==BR_INHERIT;
            const char *value=br_list_for_view(&p,view) ? (inherit ? "Default · List" : "List") :
                (inherit ? "Default · Grid" : "Grid");
            const char *hint=gallery ? "Classic only  ·  Choose Classic in R3 Settings" : view==BR_ALL ? "All games and views set to Default" :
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
        if (i==PREF_SCREEN) {
            menu_row_status(y,"Adjust library for","Edit either display while using the other",i==card_tools.row,
                false,MENU_ICON_MONITOR,false,br_style_target ? "Docked" : "Handheld",TEAL);
            continue;
        }
        if (i==PREF_TEXT || i==PREF_SPACING) {
            bool font=i==PREF_TEXT;
            static const char *const gaps[]={"Standard","Compact","Wide"};
            menu_row_status(y,font ? "Game details text" : "Cover spacing",
                br_style_target ? "Docked library" : "Handheld library",i==card_tools.row,
                false,MENU_ICON_SETTINGS_2,false,font ? (p.large[br_style_target]?"Large":"Standard") : gaps[p.gap[br_style_target]],TEAL);
            continue;
        }
        bool region=i==PREF_REGION;
        menu_row_status(y,region ? "Preferred region" : "Image quality",
            region ? "Try this region first, then other regions" : "Try smaller images if needed  ·  Up to 1 MiB",
            i==card_tools.row,false,region ? MENU_ICON_FILE_SEARCH : MENU_ICON_DOWNLOAD,false,
            region ? regions[p.region] : sizes[p.quality],TEAL);
    }
    text(GAME_MENU_X,y+16,card_tools.row==PREF_THEME ? "Preview with Left or Right. Press B to keep this theme." :
        card_tools.row>=PREF_SCREEN && card_tools.row<=PREF_SPACING ? "Gallery, Focus and List  ·  Press B to keep these settings." :
        card_tools.row==PREF_SOUNDS ? "Use Left or Right to hear the level. Game audio stays unchanged." :
        "Adjust with Left or Right. Existing covers stay in place.",MUTED,PANEL,FOOTER_TEXT,GAME_MENU_WIDTH);
}

static void draw_local_covers(const Entry *game) {
    const int x=GAME_MENU_X,w=GAME_MENU_WIDTH;
    int y=GAME_MENU_CONTEXT_Y;
    game_menu_page("Covers and backgrounds",game ? display_name(game) : "SD card",MENU_ICON_FOLDER_OPEN);
    if (card_tools.running) {
        text(x,y,atomic_load(&card_tools.request.cancel) ? "Canceling…" :
             card_tools.request.local==BR_LOCAL_APPLY ? "Saving cover…" :
             card_tools.request.local==BR_LOCAL_BACKGROUND ? "Saving background…" : "Reading SD card…",TEAL,PANEL,BODY_TEXT,w);
        return;
    }
    const BrArtPicker *p=&card_tools.picker;
    char line[544];
    snprintf(line,sizeof line,"cards/%s",p->subdir);
    text(x,y,line,TEAL,PANEL,FOOTER_TEXT,w);
    y+=46;
    if (p->data) {
        const Cover *image=&p->preview;
        int bound=p->wide ? w : 410;
        int width=image->width*410/image->height;
        if (width>bound) width=bound;
        if (width<1) width=1;
        int height=(image->height*width+image->width-1)/image->width;
        if (height>410) height=410;
        cover_pixels(x+(w-width)/2,y+(410-height)/2,width,height,image);
        y+=436;
        text(x,y,p->files[p->selected].name,TEXT,PANEL,BODY_TEXT,w);
        y+=52;
        snprintf(line,sizeof line,"%zu KiB  ·  %s",(p->size+1023)/1024,
                 p->wide ? "Apply as a cover or a Focus background." : "Use a wide image for a Focus background.");
    } else {
        unsigned start=card_tools.row/CARD_LIST_ROWS*CARD_LIST_ROWS;
        for (unsigned i=start;i<p->count && i<start+CARD_LIST_ROWS;i++,y+=GAME_MENU_ROW_STEP) {
#ifdef BR_POINTER_UI
            br_bind(&hit_map,x,y,w,GAME_MENU_ROW_HEIGHT,BR_HIT_ROW,i);
#endif
            const BrArtFile *f=p->files+i;
            game_menu_icon_row(y,f->name,f->folder ? "Folder" : f->match ? "Matches this Title ID" : "Preview image",
                i==card_tools.row,false,f->folder ? MENU_ICON_FOLDER_OPEN : MENU_ICON_FILE_SEARCH);
        }
        y+=14;
        if (p->count) snprintf(line,sizeof line,"%u / %u  ·  JPEG or PNG up to 1 MiB",card_tools.row+1,p->count);
        else strcpy(line,"No images here. Press X to transfer artwork by USB-C.");
    }
    text(x,y,card_tools.status ? card_tools.status : line,card_tools.status ? GOLD : MUTED,PANEL,FOOTER_TEXT,w);
}

static void draw_card_tools(const Entry *game,bool gallery) {
    if (card_tools.page==CARD_COVERS) { draw_local_covers(game); return; }
    if (card_tools.page==CARD_PREFERENCES) { draw_card_preferences(gallery); return; }
    if (card_tools.page) { draw_card_list(game); return; }
    game_menu_page("Library",game ? display_name(game) : "SD card",MENU_ICON_LIST_CHECKS);
    int y=GAME_MENU_CONTEXT_Y;
    const bool ready=game && game->title_id && *br_cards.dir;
    const char *unavailable=game && game->title_id ? "Check the cards folder on your SD card." : "Select a game with a known title ID.";
    const char *local="microSD or USB-C  ·  JPEG or PNG up to 1 MiB";
    BrCard row=br_card_get(&br_cards,game ? game->title_id : 0);
    const char *labels[]={"Show games","Favorite","Collection","Rename card","Original name","Look up cover","Enter GameTDB code","Covers and backgrounds","Original cover","Download missing covers"};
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
        if (i==CARD_BY_TITLE) y=menu_section(y+GAME_MENU_GROUP_GAP,"COVER");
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
