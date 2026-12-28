// SPDX-License-Identifier: GPL-2.0-only
#include "library_preferences.h"
#include "archive_inventory.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define BR_CARD_UI 1
typedef IzLibraryEntry Entry;
enum { VIEW_LIBRARY,VIEW_FILES };
enum { IZ_HOST_SWITCH1=1 };
enum { DIALOG_NONE,DIALOG_ARCHIVES };
#include "grid_sizes.inc"
typedef struct {
    Entry *items;
    size_t count,capacity,selected,library_column,first,cover_warm;
    int view,dialog,host_platform;
    bool library_cache_filtered,library_scan_complete,restore_card_view,shortcuts_refresh_pending,restore_game;
    bool archive_return,content_catalog;
    char cache_dir[512],return_game[512],switch_keys[512],notice[200];
    uint64_t cache_generation,return_member;
    size_t *archive_indices,archive_count,archive_cursor,archive_excluded_count;
    IzArchiveExcluded *archive_excluded;
    IzLibraryFocus launch_focus;
    double scroll,scroll_to,scroll_from;
} Browser;
static BrCardView card_view;
static BrCards br_cards;
static BrLibraryPrefs card_prefs;
static void notice(Browser *b,const char *message) { assert(b && message); }
#include "browser_compare.inc"
#include "startup_view.inc"
// Only discovery itself is simulated. The index, worker publication, filtering
// and focus changes are exercised using the same functions as on the console.
static void publish(Browser *b,const Entry *items,size_t count,bool complete) {
    Browser result={.count=count,.capacity=count,.library_scan_complete=complete};
    if (count) {
        result.items=malloc(count*sizeof *items);
        assert(result.items);
        memcpy(result.items,items,count*sizeof *items);
    }
    apply_library_scan(b,&result);
    free(result.items);
}
static void reconnect(void) {
    Entry items[]={{.title_id=3,.name="Games/Other.nup",.bytes=800,.nup=true,.switch2_edition=true},
                   {.title_id=2,.name="Games/Local.nup",.bytes=512,.nup=true,.switch2_edition=true}};
    uint64_t generation=0;
    assert(!mkdir("cache",0700));
    assert(br_card_put(&br_cards,&(BrCard){.id=2,.collection="Local",.favorite=1}));
    assert(iz_library_cache_write("cache",items,1,&generation));
    Browser b=open_library(false,NULL);
    assert(b.count==1 && card_view.type==BR_ALL);
    publish(&b,items,2,true);
    assert(card_view.type==BR_GROUP && card_view.scope==BR_FAVORITES && b.items[0].title_id==2);
    assert(!b.selected && br_card_visible(b.items,b.count)==1);
    free(b.items);

    assert(br_card_put(&br_cards,&(BrCard){.id=3,.favorite=1}));
    b=open_library(false,NULL);
    assert(card_view.type==BR_FAVORITES && b.items[0].title_id==3);
    publish(&b,items,1,false); // Incomplete scan, wait for the retry.
    assert(card_view.type==BR_FAVORITES && !b.library_scan_complete);
    publish(&b,items,2,true);
    assert(card_view.type==BR_GROUP && b.items[0].title_id==2);
    free(b.items);

    b=open_library(false,NULL);
    assert(b.restore_card_view);
    b.restore_card_view=false; // Successful manual selection, see library_groups.c.
    card_view=(BrCardView){.type=BR_SWITCH2};
    publish(&b,items,2,true);
    assert(card_view.type==BR_SWITCH2 && br_card_visible(b.items,b.count)==2);
    free(b.items);

    b=open_library(false,NULL);
    publish(&b,NULL,0,true);
    assert(card_view.type==BR_ALL && !b.count);
    publish(&b,items,2,true); // Later refresh must not change the view.
    assert(card_view.type==BR_ALL && br_card_visible(b.items,b.count)==2);
    free(b.items);

    for (unsigned i=0;i<2;++i) {
        b=open_library(i==0,i ? "shortcut" : NULL);
        publish(&b,items,2,true);
        assert(card_view.type==BR_ALL);
        free(b.items);
    }
    // A cached empty library and a failed discovery must not consume the
    // pending view. A file browser refresh cannot consume it either.
    assert(iz_library_cache_write("cache",NULL,0,&generation));
    b=open_library(false,NULL);
    assert(!b.count && b.restore_card_view && b.cache_generation==generation);
    publish(&b,NULL,0,false);
    assert(b.restore_card_view && card_view.type==BR_ALL);
    b.view=VIEW_FILES;
    publish(&b,NULL,0,true);
    assert(b.restore_card_view);
    b.view=VIEW_LIBRARY;
    publish(&b,items,2,true);
    assert(!b.restore_card_view && card_view.type==BR_GROUP && b.items[0].title_id==2);
    free(b.items);
    assert(br_preferences_load("startup").last.scope==BR_FAVORITES);
}
int main(void) {
    Entry items[16]={0};
    for (unsigned i=0;i<16;i++) {
        snprintf(items[i].name,sizeof items[i].name,"Game %02u",i);
        items[i].title_id=i+1;
    }
    assert(!mkdir("startup",0700) && br_cards_open(&br_cards,"startup"));
    assert(br_card_put(&br_cards,&(BrCard){.id=2,.collection="Local"}));
    BrLibraryPrefs p={.remember=true};
    assert(br_preferences_save("startup",p));
    assert(br_remember_view("startup",&p,&(BrCardView){BR_GROUP,"Local"}));
    Browser b={.items=items,.count=16};
    card_view=br_preferences_load("startup").last;
    apply_card_list(&b);
    assert(items[0].title_id==2 && !items[0].hidden && br_card_visible(items,b.count)==1);
    // Previous focus points at another title outside this view.
    position_library_card(&b,15,120);
    assert(!b.selected && !b.first && !b.library_column && b.scroll_to==0);
    // A disconnected drive cannot make an otherwise full library look empty.
    b.items++; b.count--;
    apply_card_list(&b);
    assert(card_view.type==BR_ALL && br_card_visible(b.items,b.count)==15);
    b.items--; b.count++;
    card_view=br_preferences_load("startup").last;
    apply_card_list(&b);
    assert(card_view.type==BR_GROUP && br_card_visible(b.items,b.count)==1);
    BrCards *favorites=br_folder_catalog(&br_cards,BR_FAVORITES);
    assert(favorites && br_card_put(favorites,&(BrCard){.id=2,.collection="Local"}));
    assert(br_card_put(&br_cards,&(BrCard){.id=3,.favorite=1}));
    assert(br_remember_view("startup",&p,&(BrCardView){BR_GROUP,"Local",BR_FAVORITES}));
    card_view=br_preferences_load("startup").last;
    apply_card_list(&b);
    assert(card_view.type==BR_FAVORITES && br_card_visible(b.items,b.count)==1 && items[0].title_id==3);
    assert(br_card_put(&br_cards,&(BrCard){.id=3}));
    card_view=br_preferences_load("startup").last;
    apply_card_list(&b);
    assert(card_view.type==BR_ALL && br_card_visible(b.items,b.count)==16);
    reconnect();
    br_cards_close(&br_cards);
    puts("PASS cache to fresh library, hidden focus, unavailable folder, partial scan, retry, empty scan, manual selection and shortcuts");
}
