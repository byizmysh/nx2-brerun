// SPDX-License-Identifier: GPL-2.0-only
#include "library_cards.h"
#include "library_preferences.h"
#include "library_shelf.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
typedef uint64_t u64;
typedef struct { IzLibraryEntry *items; size_t count; int dialog; size_t selected; bool shortcuts_refresh_pending,restore_card_view; } Browser;
static BrCardView card_view;
static BrLibraryPrefs card_prefs;
static unsigned warnings;
static void notice(Browser *b,const char *message) { assert(b && message); ++warnings; }
static BrCards br_cards;
enum { HidNpadButton_A=1,HidNpadButton_B=2,HidNpadButton_X=4,HidNpadButton_Y=8 };
enum { HidNpadButton_L=16,HidNpadButton_R=32,grid_up=64,grid_down=128,
       HidNpadButton_Left=256,HidNpadButton_Right=512,HidNpadButton_StickLLeft=1024,HidNpadButton_StickLRight=2048 };
enum { DIALOG_NONE,DIALOG_CARDS };
enum { CARD_MAIN,CARD_VIEWS,CARD_GROUPS,CARD_UNGROUP };
enum { CARD_VIEW,CARD_COLLECTION };
static struct {
    unsigned row,page,group_count,scope,status_filter;
    bool from_library;
    const char *groups[BR_MAX_CARDS],*status;
    BrGroupCount counts[BR_MAX_CARDS];
} card_tools;
static bool fail_sync;
extern int __real_fsync(int);
int __wrap_fsync(int fd) {
    if (fail_sync) { errno=EIO; return -1; }
    return __real_fsync(fd);
}
static const char *input;
static bool card_text(const char *caption,const char *initial,char *out,size_t cap,size_t length) {
    assert(caption && initial && (length==32 || length==64));
    if (!input) return false;
    assert(strlen(input)<cap);
    strcpy(out,input);
    return true;
}
static void card_reselect(Browser *b) {
    if (br_card_view(&br_cards,b->items,b->count,&card_view)) return;
    card_view=(BrCardView){.type=card_view.type==BR_GROUP ? card_view.scope : BR_ALL};
    if (!br_card_view(&br_cards,b->items,b->count,&card_view)) {
        card_view=(BrCardView){0};
        assert(br_card_view(&br_cards,b->items,b->count,&card_view));
    }
}
#include "library_groups.inc"
static uint32_t library_focus_offset(const Browser *b) { (void)b; return 14; }
static void position_library_card(Browser *b,size_t index,uint32_t offset) {
    assert(index<b->count && (offset==14 || offset==0));
    b->selected=index;
}
#include "library_shelf_input.inc"
static void missing_directory(void) {
    BrCards c={0};
    assert(br_cards_open(&c,"offline"));
    assert(!rename("offline","away"));
    assert(!br_card_order_save(&c,NULL));
    assert(!rename("away","offline") && br_card_order_save(&c,NULL));
    for (unsigned scope=BR_ALL;scope<=BR_SWITCH2;scope++) {
        BrCards *view=br_folder_catalog(&c,scope);
        assert(view && br_card_put(view,&(BrCard){.id=1,.favorite=!scope,.position=scope+1,.collection="Family"}));
        assert(br_card_put(view,&(BrCard){.id=2,.favorite=!scope,.position=scope ? 1 : 2}));
    }
    br_cards_close(&c);
    assert(br_cards_open(&c,"offline"));
    assert(!rename("offline","away"));
    // ENOENT on both files can mean the entire cards directory is gone.
    for (unsigned scope=BR_FAVORITES;scope<=BR_SWITCH2;scope++)
        assert(!br_folder_catalog(&c,scope));
    IzLibraryEntry items[]={{.title_id=1},{.title_id=2}};
    BrCardView favorites={.type=BR_FAVORITES};
    assert(br_card_view(&c,items,2,&favorites)==2 && items[0].manual_rank==1);
    assert(!rename("away","offline"));
    for (unsigned scope=BR_ALL;scope<=BR_SWITCH2;scope++) {
        BrCards *view=br_folder_catalog(&c,scope);
        assert(view && view->generation==2);
        BrCard row=br_card_get(view,1);
        assert(row.position==scope+1 && !strcmp(row.collection,"Family"));
        assert(br_card_put(view,&row) && br_group_edit(view,"Family","Family")==BR_GROUP_SAVED);
        assert(view->generation==2);
    }
    // The fallback order on screen must not overwrite the recovered Favorites order.
    BrCardOrder draft={0};
    assert(!br_order_for_view(&c,&draft,BR_FAVORITES,items,2,0));
    assert(br_card_view(&c,items,2,&favorites)==2 && items[0].manual_rank==2);
    IzLibraryEntry first=items[0]; items[0]=items[1]; items[1]=first;
    assert(br_order_for_view(&c,&draft,BR_FAVORITES,items,2,0));
    assert(br_commit_view_order(&c,&draft,false) && br_folder_catalog(&c,BR_FAVORITES)->generation==2);
    br_card_order_end(&draft);
    assert(!rename("offline","away"));
    for (unsigned scope=BR_ALL;scope<=BR_SWITCH2;scope++) {
        BrCards *view=br_loaded_folders(&c,scope);
        assert(!br_card_put(view,view->rows));
        assert(br_group_edit(view,"Family","Family")==BR_GROUP_FAILED);
    }
    br_cards_close(&c);
    puts("PASS retry missing cards directory, restore section ranks and folders, verify unchanged edits");
}

static void sections(void) {
    BrCards *c=&br_cards;
    assert(br_cards_open(c,"view-folders"));
    assert(!br_folder_catalog(c,BR_SEARCH) && !br_folder_catalog(c,BR_GROUP));
    assert(!br_loaded_folders(c,BR_SWITCH1) && !br_loaded_folders(c,BR_SWITCH2));
    BrCard a={.id=1,.collection="Family",.alias="Edited",.favorite=1,.position=3,.cover=17};
    assert(br_card_put(c,&a));
    IzLibraryEntry items[]={{.title_id=1,.switch1=true},{.title_id=1,.switch1=true},
        {.title_id=3,.switch1=true},{.title_id=4,.switch2_edition=true,.switch1=true}};
    Browser browser={items,4}, *b=&browser;
    card_prefs=(BrLibraryPrefs){.remember=true};
    assert(br_preferences_save(c->dir,card_prefs));
    card_view=(BrCardView){.type=BR_FAVORITES};
    card_submenu(b,CARD_GROUPS);
    assert(card_tools.group_count==0 && card_tools.scope==BR_FAVORITES && !br_loaded_folders(c,BR_SWITCH1));
    fail_sync=true; input="Family";
    card_assign_group(b,1);
    assert(card_tools.status && card_tools.page==CARD_GROUPS && !br_loaded_folders(c,BR_FAVORITES)->count);
    fail_sync=false;
    card_assign_group(b,1);
    assert(card_tools.page==CARD_MAIN && c->generation==1 && !b->shortcuts_refresh_pending);
    card_submenu(b,CARD_GROUPS);
    assert(card_tools.group_count==1 && card_tools.counts[0].present==1);
    card_assign_group(b,1);
    assert(card_tools.page==CARD_GROUPS && card_tools.row==2 && strstr(card_tools.status,"exists"));
    card_submenu(b,CARD_VIEWS);
    card_tools.row=BR_GROUP;
    card_select_view(b);
    assert(card_view.scope==BR_FAVORITES && card_view.type==BR_GROUP && !items[0].hidden && items[2].hidden);
    assert(br_preferences_load(c->dir).last.scope==BR_FAVORITES);
    card_return_to_shelf(b);
    assert(card_view.type==BR_FAVORITES && card_tools.scope==BR_FAVORITES && card_tools.row==BR_GROUP);
    assert(!items[0].hidden && items[2].hidden);
    card_shelf_input(b,HidNpadButton_B);
    assert(!b->dialog && br_preferences_load(c->dir).last.type==BR_FAVORITES);
    card_view=(BrCardView){.type=BR_SWITCH1};
    card_submenu(b,CARD_GROUPS);
    input="Weekend"; card_assign_group(b,1);
    card_submenu(b,CARD_GROUPS);
    card_tools.row=2; card_assign_group(b,3);
    BrCards *sw1=br_folder_catalog(c,BR_SWITCH1);
    assert(sw1 && sw1->count==2 && !br_loaded_folders(c,BR_SWITCH2));
    assert(br_card_put(sw1,&(BrCard){.id=4,.collection="Weekend"}));
    card_submenu(b,CARD_VIEWS);
    assert(card_tools.group_count==1 && card_tools.counts[0].present==2 && card_tools.counts[0].total==3);
    card_tools.row=BR_GROUP; card_select_view(b);
    assert(!items[0].hidden && !items[2].hidden && items[3].hidden);
    BrLibraryPrefs remembered=br_preferences_load(c->dir);
    assert(remembered.last.scope==BR_SWITCH1 && !strcmp(remembered.last.query,"Weekend"));
    card_view=(BrCardView){.type=BR_SWITCH2};
    card_submenu(b,CARD_GROUPS);
    input="Weekend"; card_assign_group(b,4);
    card_submenu(b,CARD_VIEWS);
    card_tools.row=BR_GROUP;
    input="Travel"; assert(card_group_input(b,HidNpadButton_X));
    assert(!strcmp(card_tools.groups[0],"Travel") && !strcmp(br_card_get(sw1,1).collection,"Weekend"));
    remembered=br_preferences_load(c->dir);
    assert(remembered.last.scope==BR_SWITCH1 && !strcmp(remembered.last.query,"Weekend"));
    assert(card_group_input(b,HidNpadButton_Y) && card_group_input(b,HidNpadButton_A));
    assert(!card_tools.group_count && sw1->count==3 && br_folder_catalog(c,BR_FAVORITES)->count==1);
    BrCard original=br_card_get(c,1);
    assert(!memcmp(&original,&a,sizeof a) && c->generation==1);
    original.favorite=0;assert(br_card_put(c,&original));
    assert(!br_card_view(c,items,4,&(BrCardView){BR_GROUP,"Family",BR_FAVORITES}));
    assert(br_card_view(c,items,4,&(BrCardView){BR_GROUP,"Family"})==2);
    assert(br_card_put(c,&a) && br_card_view(c,items,4,&(BrCardView){BR_GROUP,"Family",BR_FAVORITES})==2);
    // Disk roundtrip, shared file with two cards, and independent backup generations.
    br_cards_close(c);assert(br_cards_open(c,"view-folders"));
    assert(!br_loaded_folders(c,BR_SWITCH1));
    assert(br_card_view(c,items,4,&remembered.last)==3);
    assert(!br_loaded_folders(c,BR_FAVORITES));
    assert(br_card_get(c,1).favorite && !strcmp(br_card_get(c,1).alias,"Edited"));
    br_cards_close(c);
    // A misplaced file from another view cannot be rotated out as corrupt.
    assert(!rename("view-folders/switch1-1.dat","view-folders/moved"));
    assert(!rename("view-folders/library-1.dat","view-folders/switch1-1.dat"));
    assert(br_cards_open(c,"view-folders"));
    sw1=br_folder_catalog(c,BR_SWITCH1);
    assert(sw1 && sw1->generation==2);
    assert(!br_card_put(sw1,&(BrCard){.id=7,.collection="No"}));
    br_cards_close(c);
    assert(!rename("view-folders/switch1-1.dat","view-folders/library-1.dat"));
    assert(!rename("view-folders/moved","view-folders/switch1-1.dat"));
    assert(!truncate("view-folders/switch1-1.dat",10));
    assert(br_cards_open(c,"view-folders") && br_folder_catalog(c,BR_SWITCH1)->generation==2);
    br_cards_close(c);
    assert(!truncate("view-folders/switch1-0.dat",10));
    assert(br_cards_open(c,"view-folders") && !br_folder_catalog(c,BR_SWITCH1));
    card_view=(BrCardView){.type=BR_SWITCH1};
    card_tools.page=CARD_MAIN; card_submenu(b,CARD_GROUPS);
    assert(card_tools.page==CARD_MAIN && card_tools.status && !card_tools.group_count);
    card_tools.status="Saved.";
    card_return_to_shelf(b);
    assert(card_tools.page==CARD_VIEWS && card_tools.status && strstr(card_tools.status,"Cannot read"));
    card_shelf_input(b,HidNpadButton_B);
    assert(br_card_view(c,items,4,&(BrCardView){BR_GROUP,"Family"})==2);
    assert(br_card_view(c,items,4,&(BrCardView){BR_GROUP,"Family",BR_FAVORITES})==2);
    br_cards_close(c);
    puts("PASS same-name folders in separate views, rename, delete, failed sync, favorite changes, edition filters, independent recovery");
}

static void edited_view(void) {
    IzLibraryEntry items[]={{.title_id=1,.switch1=true},{.title_id=2,.switch1=true}};
    Browser b={items,2,DIALOG_CARDS};
    assert(br_cards_open(&br_cards,"edit-view"));
    assert(br_card_put(&br_cards,&(BrCard){.id=1,.favorite=1}));
    assert(br_card_put(&br_cards,&(BrCard){.id=2,.favorite=1}));
    BrCards *fav=br_folder_catalog(&br_cards,BR_FAVORITES);
    assert(fav && br_card_put(fav,&(BrCard){.id=1,.collection="Family"}));
    card_view=(BrCardView){BR_GROUP,"Family",BR_FAVORITES};
    card_prefs=(BrLibraryPrefs){.remember=true,.last=card_view};
    assert(br_preferences_save(br_cards.dir,card_prefs));
    card_submenu(&b,CARD_GROUPS);
    card_tools.row=1; card_assign_group(&b,1);
    assert(card_view.type==BR_FAVORITES);
    card_submenu(&b,CARD_GROUPS);
    b.selected=1;
    input="Family"; card_assign_group(&b,2);
    assert(br_preferences_load(br_cards.dir).last.type==BR_FAVORITES);
    assert(br_card_put(&br_cards,&(BrCard){.id=1}));
    card_edit_done(&b,1);
    assert(card_view.type==BR_FAVORITES);
    assert(br_card_put(&br_cards,&(BrCard){.id=2}));
    card_edit_done(&b,2);
    assert(card_view.type==BR_ALL && br_preferences_load(br_cards.dir).last.type==BR_ALL);
    assert(!strcmp(br_card_get(fav,2).collection,"Family"));
    b.dialog=DIALOG_CARDS;
    card_submenu(&b,CARD_VIEWS);
    card_tools.row=BR_FAVORITES;
    card_select_view(&b);
    assert(card_tools.page==CARD_VIEWS && card_tools.scope==BR_FAVORITES);
    assert(card_tools.row==BR_GROUP && card_tools.group_count==1 && !card_tools.counts[0].present);
    assert(strstr(card_tools.status,"manage") && card_view.type==BR_ALL);
    assert(br_card_visible(items,2)==2 && br_preferences_load(br_cards.dir).last.type==BR_ALL);
    input="Weekend";
    assert(card_group_input(&b,HidNpadButton_X) && !strcmp(br_card_get(fav,2).collection,"Weekend"));
    card_select_view(&b);
    assert(strstr(card_tools.status,"No matching") && card_view.type==BR_ALL && b.dialog==DIALOG_CARDS);
    assert(card_group_input(&b,HidNpadButton_Y) && card_group_input(&b,HidNpadButton_A));
    assert(!card_tools.group_count && !br_card_get(fav,2).collection[0] && card_view.type==BR_ALL);
    card_tools.row=BR_FAVORITES;
    card_select_view(&b);
    assert(strstr(card_tools.status,"No matching") && card_tools.row==BR_FAVORITES);
    BrCards *sw2=br_folder_catalog(&br_cards,BR_SWITCH2);
    assert(sw2 && br_card_put(sw2,&(BrCard){.id=3,.collection="Gone"}));
    card_tools.row=BR_SWITCH2;
    card_select_view(&b);
    assert(card_tools.scope==BR_SWITCH2 && card_tools.row==BR_GROUP && card_tools.group_count==1);
    card_shelf_input(&b,HidNpadButton_B);
    assert(card_view.type==BR_ALL && br_card_visible(items,2)==2);
    br_cards_close(&br_cards);
    puts("PASS manage hidden folders without marking a favorite or opening an empty platform");
    puts("PASS startup view after emptying a folder, reusing its name and unmarking the last favorite");
}

static void quick_search(void) {
    IzLibraryEntry entries[]={{.name="Games/Multi.xci",.collection=true,.title_id=11,.title="First"},
                              {.name="Games/Multi.xci",.collection=true,.title_id=12,.title="Second"}};
    Browser b={.items=entries,.count=2,.selected=1};
    assert(br_cards_open(&br_cards,"quick"));
    assert(br_card_put(&br_cards,&(BrCard){.id=11,.favorite=true}));
    assert(br_card_put(&br_cards,&(BrCard){.id=12,.favorite=true}));
    card_choose_view(&b,BR_FAVORITES);
    b.selected=0;
    card_choose_view(&b,BR_ALL);
    assert(b.selected==1);
    card_choose_view(&b,BR_FAVORITES);
    assert(b.selected==0);
    input="missing";
    card_choose_view(&b,BR_SEARCH);
    assert(card_view.type==BR_FAVORITES && b.selected==0 && !entries[0].hidden);
    input="Second";
    card_choose_view(&b,BR_SEARCH);
    assert(card_view.type==BR_SEARCH && entries[0].hidden && !entries[1].hidden);
    b.selected=1;
    card_return_to_shelf(&b);
    assert(card_view.type==BR_FAVORITES && !b.dialog && b.selected==0);
    card_choose_view(&b,BR_RECENT);
    assert(card_view.type==BR_FAVORITES && strstr(card_tools.status,"No recent"));
    br_cards.recent.keys[0]=br_recent_key(entries[0].name,11);
    card_choose_view(&b,BR_RECENT);
    assert(card_view.type==BR_RECENT && !entries[0].hidden && entries[1].hidden);
    br_cards_close(&br_cards);
    memset(&view_memory,0,sizeof view_memory);
    memset(&card_tools,0,sizeof card_tools);
    card_view=(BrCardView){0};
    input=NULL;
    puts("PASS independent view cursors, search return, empty Recent and distinct XCI members");
}
static void filtered_view(void) {
    IzLibraryEntry items[]={
        {.title_id=1,.name="prepared",.switch1=true,.needs_exefs=true},
        {.title_id=2,.name="broken",.switch1=true,.incomplete=true},
        {.title_id=UINT64_C(0x0400000000000100),.name="native",.nup=true},
        {.title_id=UINT64_C(0x0100000000000100),.name="edition",.switch2_edition=true,.needs_exefs=true}
    };
    Browser b={items,4,DIALOG_CARDS};
    assert(br_cards_open(&br_cards,"filter-view"));
    card_view=(BrCardView){0};
    card_prefs=(BrLibraryPrefs){.remember=true,.theme=BR_DUSK,.region=2};
    card_prefs.layouts[BR_RECENT-1]=BR_LIST;
    assert(br_preferences_save(br_cards.dir,card_prefs));
    assert(br_card_put(&br_cards,&(BrCard){.id=1,.favorite=1,.position=8,.collection="Keep"}));
    card_submenu(&b,CARD_VIEWS);
    card_shelf_input(&b,HidNpadButton_Y);
    assert(card_tools.status_filter==BR_READY && card_view.type==BR_ALL);
    card_tools.row=BR_SWITCH1;
    card_shelf_input(&b,HidNpadButton_A);
    assert(card_view.type==BR_READY && card_view.scope==BR_SWITCH1 && !items[0].hidden);
    assert(items[1].hidden && items[2].hidden && items[3].hidden);
    BrLibraryPrefs stored=br_preferences_load(br_cards.dir);
    assert(br_preferences_equal(&stored,&card_prefs) && stored.last.type==BR_READY && stored.last.scope==BR_SWITCH1);
    card_submenu(&b,CARD_VIEWS);
    assert(card_tools.row==BR_SWITCH1 && card_tools.status_filter==BR_READY);
    card_shelf_input(&b,HidNpadButton_Y);
    card_tools.row=BR_SWITCH2;
    card_shelf_input(&b,HidNpadButton_A);
    stored=br_preferences_load(br_cards.dir);
    assert(stored.last.type==BR_ATTENTION && stored.last.scope==BR_SWITCH2);
    assert(!items[3].hidden && items[0].hidden && items[1].hidden && items[2].hidden);
    br_cards.switch1_host=true;
    assert(br_card_view(&br_cards,items,4,&stored.last)==2 && !items[2].hidden && !items[3].hidden);
    card_submenu(&b,CARD_VIEWS);
    card_tools.row=BR_FAVORITES;
    card_shelf_input(&b,HidNpadButton_A);
    assert(card_tools.status && card_view.type==BR_ATTENTION && card_view.scope==BR_SWITCH2);
    card_shelf_input(&b,HidNpadButton_Y);
    assert(!card_tools.status_filter);
    card_shelf_input(&b,HidNpadButton_A);
    assert(card_view.type==BR_FAVORITES && !items[0].hidden);
    BrCard c=br_card_get(&br_cards,1);
    assert(c.position==8 && !strcmp(c.collection,"Keep"));
    assert(!br_remember_view(br_cards.dir,&card_prefs,&(BrCardView){.type=BR_READY,.scope=BR_GROUP}));
    br_cards_close(&br_cards);
    puts("PASS status filters, host-aware scope, remembered view, empty matches and folder isolation");
}

int main(void) {
    quick_search();
    IzLibraryEntry items[]={{.title_id=1,.collection=true},{.title_id=1},{.title_id=3},{.title_id=5}};
    Browser browser={items,4}, *b=&browser;
    BrCards *c=&br_cards;
    assert(!mkdir("groups",0700) && br_cards_open(c,"groups"));
    BrCard a={.id=1,.collection="A",.alias="Edited",.favorite=1,.position=3,.cover=17};
    assert(br_card_put(c,&a));
    assert(br_card_put(c,&(BrCard){.id=2,.collection="A"}));
    assert(br_card_put(c,&(BrCard){.id=3,.collection="B"}));
    assert(br_card_put(c,&(BrCard){.id=4,.collection="Unavailable"}));
    uint64_t gen=c->generation;
    assert(br_group_edit(c,"A","x\n")==BR_GROUP_FAILED);
    assert(br_group_edit(c,"A"," ")==BR_GROUP_FAILED);
    assert(br_group_edit(c,"missing","test")==BR_GROUP_FAILED);
    assert(br_group_edit(c,"A","A")==BR_GROUP_SAVED);
    b->dialog=DIALOG_CARDS;
    card_prefs.remember=true;
    assert(br_preferences_save(c->dir,card_prefs));
    card_submenu(b,CARD_VIEWS);
    card_shelf_input(b,HidNpadButton_R);
    assert(card_tools.row==BR_GROUP+2);
    b->restore_card_view=true;
    card_shelf_input(b,HidNpadButton_A);
    assert(b->restore_card_view);
    assert(b->dialog==DIALOG_CARDS && card_view.type==BR_ALL && strstr(card_tools.status,"No matching"));
    card_shelf_input(b,HidNpadButton_Left);
    card_shelf_input(b,HidNpadButton_StickLLeft);
    card_shelf_input(b,HidNpadButton_A);
    assert(!b->restore_card_view && !b->dialog && card_view.type==BR_GROUP && !strcmp(card_view.query,"A"));
    BrLibraryPrefs prefs=br_preferences_load("groups");
    assert(prefs.remember && prefs.last.type==BR_GROUP && !strcmp(prefs.last.query,"A"));
    b->restore_card_view=true;
    card_return_to_shelf(b);
    assert(!b->restore_card_view && card_view.type==BR_ALL && b->dialog==DIALOG_CARDS && card_tools.row==BR_GROUP);
    assert(card_tools.from_library && !items[2].hidden);
    card_shelf_input(b,HidNpadButton_B);
    assert(!b->dialog && !card_tools.from_library);
    assert(br_preferences_load("groups").last.type==BR_ALL);
    // A row left over from a closed shelf must not open a stale pointer.
    card_tools.row=BR_GROUP;
    card_shelf_input(b,HidNpadButton_A);
    assert(card_view.type==BR_ALL);
    card_submenu(b,CARD_VIEWS);
    card_tools.row=BR_GROUP;
    fail_sync=true;
    b->restore_card_view=true;
    card_shelf_input(b,HidNpadButton_A);
    assert(!b->restore_card_view && warnings==1 && card_view.type==BR_GROUP && card_prefs.last.type==BR_ALL);
    fail_sync=false;
    assert(br_remember_view("groups",&card_prefs,&card_view));
    card_view=(BrCardView){BR_GROUP,"A"};
    card_submenu(b,CARD_VIEWS);
    assert(card_tools.group_count==3 && card_tools.row==BR_GROUP);
    assert(card_tools.counts[0].total==2 && card_tools.counts[0].present==1);
    assert(card_tools.counts[1].total==1 && card_tools.counts[1].present==1);
    assert(card_tools.counts[2].total==1 && card_tools.counts[2].present==0);
    assert(card_group_input(b,HidNpadButton_X) && c->generation==gen);
    input="B";
    assert(card_group_input(b,HidNpadButton_X) && strstr(card_tools.status,"in use"));
    fail_sync=true;
    input="Zelda";
    assert(card_group_input(b,HidNpadButton_X) && c->generation==gen && !strcmp(card_view.query,"A"));
    assert(!strcmp(card_tools.groups[0],"A"));
    fail_sync=false;
    assert(card_group_input(b,HidNpadButton_X) && c->generation==++gen && !strcmp(card_view.query,"Zelda"));
    prefs=br_preferences_load("groups");
    assert(prefs.remember && !strcmp(prefs.last.query,"Zelda"));
    assert(!strcmp(br_card_get(c,2).collection,"Zelda") && card_tools.row==BR_GROUP+2);
    assert(!items[0].hidden && items[0].collection && !items[1].hidden && items[2].hidden);
    assert(card_group_input(b,HidNpadButton_Y) && card_tools.page==CARD_UNGROUP);
    assert(card_group_input(b,HidNpadButton_B|HidNpadButton_A) && card_tools.page==CARD_VIEWS && c->generation==gen);
    assert(card_group_input(b,HidNpadButton_Y) && card_group_input(b,HidNpadButton_A));
    assert(c->generation==++gen && card_view.type==BR_ALL && !items[2].hidden && c->count==3);
    assert(br_preferences_load("groups").last.type==BR_ALL);
    memset(a.collection,0,sizeof a.collection);
    BrCard check=br_card_get(c,1);
    assert(!memcmp(&check,&a,sizeof a));
    assert(card_tools.group_count==2 && card_tools.row==BR_ALL);
    BrCards stale={0};
    assert(br_cards_open(&stale,"groups"));
    card_tools.row=BR_GROUP+1;
    assert(card_group_input(b,HidNpadButton_Y) && card_group_input(b,HidNpadButton_A));
    assert(!strcmp(card_tools.groups[0],"B") && card_tools.row==BR_GROUP);
    assert(br_group_edit(&stale,"B","wrong")==BR_GROUP_FAILED);
    br_cards_close(&stale);
    br_cards_close(c);
    assert(br_cards_open(c,"groups") && c->count==2 && !strcmp(br_card_get(c,3).collection,"B"));
    check=br_card_get(c,1);
    assert(!memcmp(&check,&a,sizeof a));
    assert(br_card_put(c,&(BrCard){.id=1}) && br_group_edit(c,"B","")==BR_GROUP_SAVED);
    br_cards_close(c);
    assert(br_cards_open(c,"groups") && !c->count);
    br_cards_close(c);
    c->count=BR_MAX_CARDS;
    c->rows=calloc(c->count,sizeof *c->rows);
    assert(c->rows);
    for (size_t i=0;i<c->count;i++) {
        c->rows[i].id=i+1;
        snprintf(c->rows[i].collection,sizeof a.collection,"Folder %04zu",i);
    }
    items[3].title_id=BR_MAX_CARDS;
    card_submenu(b,CARD_VIEWS);
    assert(card_tools.group_count==BR_MAX_CARDS && card_tools.counts[BR_MAX_CARDS-1].present==1);
    br_cards_close(c);
    for (unsigned n=BR_GROUP;n<=BR_MAX_CARDS+BR_GROUP;n++) {
        const int steps[]={-9,-3,-1,0,1,3,9};
        for (unsigned i=0;i<7;i++) {
            assert(br_shelf_step(0,n,steps[i])<n);
            assert(br_shelf_step(n-1,n,steps[i])<n);
        }
        assert(br_shelf_step(n-2,n,1)==n-1 && br_shelf_step(0,n,-1)==0);
    }
    assert(br_shelf_step(5,7,3)==6 && br_shelf_step(5,6,3)==5);
    assert(br_shelf_step(9,12,-9)==0 && br_shelf_step(8,12,9)==11);
    missing_directory();
    sections();
    edited_view();
    filtered_view();
    puts("Collections passed, including unavailable games, stale catalogs, write failure and 8192 folders.");
}
