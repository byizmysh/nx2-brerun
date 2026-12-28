// SPDX-License-Identifier: GPL-2.0-only
#include "library_cards.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
typedef uint64_t u64;
typedef IzLibraryEntry Entry;
typedef struct { Entry *items; size_t count,selected; unsigned dialog; } Browser;
static BrCardView card_view;
static BrCards br_cards;
static struct { BrCardOrder order; const char *status; unsigned page; bool reset_order; } card_tools;
enum { HidNpadButton_A=1,HidNpadButton_B=2,HidNpadButton_Y=4,HidNpadButton_L=8,HidNpadButton_R=16,
       grid_up=32,grid_down=64,CARD_LIST_ROWS=9,CARD_MAIN=0,CARD_ARRANGE=4,DIALOG_NONE=0 };
#define BR_CARD_UI 1
#include "browser_compare.inc"
static void card_reselect(Browser *b) {
    u64 id=b->items[b->selected].title_id;
    br_card_view(&br_cards,b->items,b->count,&card_view);
    qsort(b->items,b->count,sizeof *b->items,entry_order);
    for (size_t i=0;i<b->count;i++) if (id==b->items[i].title_id) { b->selected=i;return; }
    assert(0);
}
#include "library_arrange.inc"
static bool broken;
extern int __real_fsync(int);
int __wrap_fsync(int fd) {
    if (broken) { errno=ENOSPC;return -1; }
    return __real_fsync(fd);
}
static void returning_favorite(void) {
    Entry rows[]={{.title_id=1,.name="A"},{.title_id=1,.name="Z"},
                  {.title_id=2,.name="M"},{.title_id=3,.name="Q"}};
    Browser b={rows,4,0,44};
    assert(br_cards_open(&br_cards,"returning-favorite"));
    for (unsigned i=1;i<=3;i++) assert(br_card_put(&br_cards,&(BrCard){.id=i,.favorite=1}));
    card_view=(BrCardView){.type=BR_FAVORITES};
    card_reselect(&b);
    // Both copies of ID 1 move to the end, giving M, Q, A/Z.
    card_begin_move(&b);
    card_move_input(&b,HidNpadButton_R);
    card_move_input(&b,HidNpadButton_A);
    assert(rows[0].title_id==2 && rows[1].title_id==3 && b.selected==2);
    // Temporarily hide M. Moving A/Z above Q must leave M's slot reserved.
    assert(br_card_put(&br_cards,&(BrCard){.id=2}));
    card_reselect(&b);
    card_begin_move(&b);
    card_move_input(&b,grid_up);
    card_move_input(&b,HidNpadButton_A);
    assert(rows[0].title_id==1 && rows[1].title_id==1 && rows[2].title_id==3 && rows[3].hidden);
    br_cards_close(&br_cards);
    assert(br_cards_open(&br_cards,"returning-favorite"));
    assert(br_card_put(&br_cards,&(BrCard){.id=2,.favorite=1}));
    card_reselect(&b);
    assert(rows[0].title_id==2 && rows[1].title_id==1 && rows[2].title_id==1 && rows[3].title_id==3);
    assert(rows[0].manual_rank==1 && rows[1].manual_rank==2 && rows[3].manual_rank==3);
    assert(br_card_put(&br_cards,&(BrCard){.id=2,.favorite=1,.alias="ZZ"}));
    card_reselect(&b);
    assert(rows[0].title_id==2 && rows[1].title_id==1 && rows[2].title_id==1);
    br_cards_close(&br_cards);
    puts("PASS returning favorite keeps its position and copies stay together across rename and reload");
}

static void small_view_large_library(void) {
    const size_t count=BR_MAX_CARDS+1;
    Entry *rows=calloc(count,sizeof *rows);
    assert(rows && br_cards_open(&br_cards,"large-library"));
    for (size_t i=0;i<count;i++) {
        rows[i].title_id=i+1;
        snprintf(rows[i].name,sizeof rows[i].name,"Game %05zu",i+1);
    }
    Browser b={rows,count,0,44};
    for (unsigned i=1;i<=3;i++) assert(br_card_put(&br_cards,&(BrCard){.id=i,.favorite=1}));
    card_view=(BrCardView){.type=BR_FAVORITES};
    card_reselect(&b);
    assert(br_card_visible(rows,count)==3);
    // The full hidden tail must still be checked for a missed favorite.
    rows[count-1].title_id=1;
    card_begin_move(&b);
    assert(!card_tools.order.rows);
    rows[count-1].title_id=count;
    card_begin_move(&b);
    assert(card_tools.order.count==3 && card_tools.order.visible_count==3);
    card_move_input(&b,HidNpadButton_R);
    card_move_input(&b,HidNpadButton_A);
    br_cards_close(&br_cards);
    assert(br_cards_open(&br_cards,"large-library"));
    card_reselect(&b);
    assert(rows[0].title_id==2 && rows[1].title_id==3 && rows[2].title_id==1 && rows[3].hidden);
    card_view=(BrCardView){0};
    card_reselect(&b);
    card_begin_move(&b);
    assert(!card_tools.order.rows && rows[0].title_id==1);
    br_cards_close(&br_cards);
    free(rows);
    puts("PASS three favorites can be arranged in a library of 8193 entries");
}

static void section_order(void) {
    Entry rows[]={{.title_id=1,.name="A",.switch1=true},
        {.title_id=2,.name="B",.switch1=true},
        {.title_id=2,.name="B2",.switch1=true},
        {.title_id=3,.name="C",.switch2_edition=true,.switch1=true},
        {.title_id=4,.name="D",.nup=true,.switch2_edition=true}};
    Browser b={rows,5,0,44};
    BrCardOrder *order=&card_tools.order;
    assert(br_cards_open(&br_cards,"view-order"));
    for (unsigned i=1;i<=4;i++) {
        BrCard row={.id=i,.favorite=i<=3,.position=5-i,.collection="Global"};
        assert(br_card_put(&br_cards,&row));
    }
    BrCards *favorites=br_folder_catalog(&br_cards,BR_FAVORITES);
    assert(br_card_put(favorites,&(BrCard){.id=2,.collection="Weekend"}));
    assert(br_card_put(favorites,&(BrCard){.id=3,.collection="Weekend"}));
    uint64_t before=br_cards.generation;
    card_view=(BrCardView){.type=BR_FAVORITES};
    card_reselect(&b);
    assert(rows[0].title_id==3 && rows[1].title_id==2 && !rows[3].hidden && rows[4].hidden);
    assert(!favorites->ordered);
    card_begin_move(&b);
    assert(order->scope==BR_FAVORITES && order->count==3 && order->visible_count==4);
    card_move_input(&b,HidNpadButton_L);
    broken=true;
    card_move_input(&b,HidNpadButton_A);
    assert(order->rows && !favorites->ordered && br_cards.generation==before);
    broken=false;
    // The visible set must still be the same at confirmation.
    rows[4].hidden=false;
    card_move_input(&b,HidNpadButton_A);
    assert(order->rows && !favorites->ordered);
    rows[4].hidden=true;
    card_move_input(&b,HidNpadButton_A);
    assert(!order->rows && favorites->ordered && br_cards.generation==before);
    assert(!b.selected && rows[0].title_id==1 && rows[1].title_id==3 && rows[2].title_id==2 && rows[3].title_id==2);
    assert(br_card_get(&br_cards,1).position==4 && !br_card_get(favorites,4).position);
    assert(!strcmp(br_card_get(favorites,2).collection,"Weekend"));
    br_cards_close(&br_cards);
    assert(br_cards_open(&br_cards,"view-order"));
    // Reopen Favorites with a missing directory, then reconnect before Move card.
    assert(!rename("view-order","view-away"));
    card_view=(BrCardView){.type=BR_FAVORITES};
    card_reselect(&b);
    assert(rows[0].title_id==3 && rows[b.selected].title_id==1);
    card_begin_move(&b);
    assert(!order->rows && !br_loaded_folders(&br_cards,BR_FAVORITES));
    assert(!rename("view-away","view-order"));
    card_begin_move(&b);
    assert(order->rows && rows[0].title_id==1 && !b.selected && order->rows[0].id==1);
    card_move_input(&b,HidNpadButton_A);
    assert(!order->rows && rows[0].title_id==1 && !b.selected);
    puts("PASS Move card retries a disconnected view and restores its own order without a restart");
    card_view=(BrCardView){BR_GROUP,"Weekend",BR_FAVORITES};
    card_reselect(&b);
    assert(rows[0].title_id==3 && rows[1].title_id==2 && br_card_visible(rows,5)==3);
    card_begin_move(&b);assert(!order->rows);
    card_view=(BrCardView){.type=BR_SWITCH1};
    card_reselect(&b);
    assert(rows[0].title_id==2 && rows[1].title_id==2 && rows[2].title_id==1 && rows[3].hidden);
    card_begin_move(&b);
    card_move_input(&b,HidNpadButton_L);
    card_move_input(&b,HidNpadButton_A);
    assert(rows[0].title_id==1 && rows[1].title_id==2 && rows[2].title_id==2);
    assert(br_folder_catalog(&br_cards,BR_SWITCH1)->ordered);
    card_view=(BrCardView){.type=BR_SWITCH2};
    b.selected=3;
    card_reselect(&b);
    b.selected=1;
    assert(rows[0].title_id==4 && rows[1].title_id==3 && rows[2].hidden);
    card_begin_move(&b);
    card_move_input(&b,HidNpadButton_L);
    card_move_input(&b,HidNpadButton_A);
    assert(rows[0].title_id==3 && rows[1].title_id==4);
    assert(br_folder_catalog(&br_cards,BR_SWITCH2)->ordered);
    card_view=(BrCardView){.type=BR_FAVORITES};
    card_reselect(&b);
    assert(rows[0].title_id==1 && rows[1].title_id==3 && rows[2].title_id==2);
    // Reset just this view and retain its folders, both platform orders and global ranks.
    card_begin_move(&b);
    card_move_input(&b,HidNpadButton_Y);
    card_move_input(&b,HidNpadButton_A);
    assert(rows[0].title_id==3 && rows[1].title_id==2 && rows[3].title_id==1);
    favorites=br_folder_catalog(&br_cards,BR_FAVORITES);
    assert(!favorites->ordered && favorites->count==2 && !strcmp(br_card_get(favorites,2).collection,"Weekend"));
    assert(br_folder_catalog(&br_cards,BR_SWITCH1)->ordered && br_folder_catalog(&br_cards,BR_SWITCH2)->ordered);
    // Another writer may have removed a favorite while this dialog was open.
    card_begin_move(&b);
    assert(order->rows);
    BrCards other={0};
    assert(br_cards_open(&other,"view-order"));
    BrCard changed=br_card_get(&other,2); changed.favorite=false;
    assert(br_card_put(&other,&changed));br_cards_close(&other);
    card_move_input(&b,HidNpadButton_A);
    assert(order->rows && !favorites->ordered && br_cards.generation==before);
    card_move_input(&b,HidNpadButton_B);
    br_cards_close(&br_cards);
    assert(br_cards_open(&br_cards,"view-order"));
    card_view=(BrCardView){0};
    card_reselect(&b);
    assert(rows[0].title_id==4 && rows[1].title_id==3 && rows[2].title_id==2 && rows[4].title_id==1);
    assert(br_card_get(&br_cards,1).position==4 && !br_card_get(&br_cards,2).favorite);
    br_cards_close(&br_cards);
    puts("PASS independent section ranks, inherited order, Edition, duplicates, interrupted write, stale favorites and per-view reset");
}
static void recent_ranks(void) {
    Entry rows[]={{.title_id=1,.name="Games/A.nsp"},{.title_id=2,.name="Games/B.nsp"},
                  {.title_id=3,.name="Games/C.nsp"}};
    BrCards cards={0};
    assert(br_cards_open(&cards,"recent-order"));
    assert(br_card_put(&cards,&(BrCard){.id=3,.position=1}));
    cards.recent.keys[0]=br_recent_key(rows[1].name,0);
    cards.recent.keys[1]=br_recent_key(rows[0].name,0);
    assert(br_card_view(&cards,rows,3,&(BrCardView){.type=BR_RECENT})==2);
    qsort(rows,3,sizeof *rows,entry_order);
    assert(rows[0].title_id==2 && rows[1].title_id==1 && rows[2].hidden);
    assert(br_card_view(&cards,rows,3,&(BrCardView){0})==3);
    qsort(rows,3,sizeof *rows,entry_order);
    assert(rows[0].title_id==3 && rows[1].title_id==1 && !rows[2].hidden);
    br_cards_close(&cards);
    puts("PASS recent sorting and unchanged manual order");
}
int main(void) {
    recent_ranks();
    // IDs 2 and 3 share one physical XCI. ID 2 has a second copy.
    Entry items[6]={{.name="1",.title_id=1},{.name="2.xci",.title_id=2,.title="B"},
                    {.name="2.xci",.title_id=3,.title="Copper"},{.name="3",.title_id=2,.title="D"},
                    {.name="4"},{.name="5",.title_id=4,.title="A"}};
    Browser b={items,5,3,44};
    BrCardOrder *order=&card_tools.order;
    assert(!mkdir("arrangement",0700) && br_cards_open(&br_cards,"arrangement"));
    BrCard saved={.id=2,.alias="Renamed",.collection="Home",.favorite=1,.cover=125};
    assert(br_card_put(&br_cards,&saved));
    uint64_t before=br_cards.generation;
    card_view.type=BR_FAVORITES;
    card_begin_move(&b);
    assert(!order->rows && card_tools.status);
    card_view.type=BR_ALL;
    assert(!br_card_order_begin(order,items,5,4));
    assert(!br_card_order_begin(order,items,8193,0));
    items[1].hidden=true;
    assert(!br_card_order_begin(order,items,5,0));
    items[1].hidden=false;
    card_begin_move(&b);
    assert(order->count==3 && order->cursor==1 && order->rows[1].id==2);
    card_move_input(&b,HidNpadButton_R);
    assert(order->cursor==2);
    card_move_input(&b,HidNpadButton_L);
    assert(!order->cursor);
    card_move_input(&b,grid_down);
    card_move_input(&b,grid_up);
    assert(order->rows[0].id==2);
    card_move_input(&b,HidNpadButton_B);
    assert(!order->rows && br_cards.generation==before);
    card_begin_move(&b);
    card_move_input(&b,grid_up);
    items[0].title_id=99;
    card_move_input(&b,HidNpadButton_A);
    assert(br_cards.generation==before && order->rows);
    items[0].title_id=1;
    broken=true;
    card_move_input(&b,HidNpadButton_A);
    assert(card_tools.page==CARD_ARRANGE && order->rows && br_cards.generation==before);
    broken=false;
    card_move_input(&b,HidNpadButton_A);
    assert(!order->rows && b.dialog==DIALOG_NONE && br_cards.generation==before+1);
    assert(!b.selected && items[0].title_id==2 && items[1].title_id==2 && items[2].title_id==1 && items[3].title_id==3);
    assert(!items[4].manual_rank && !items[4].title_id);
    br_cards_close(&br_cards);
    assert(br_cards_open(&br_cards,"arrangement"));
    BrCard got=br_card_get(&br_cards,2);
    assert(got.position==1 && !strcmp(got.alias,"Renamed") && got.favorite && !strcmp(got.collection,"Home") && got.cover==125);
    b.count=6;
    card_reselect(&b);
    assert(!items[4].manual_rank && !items[5].manual_rank && !b.selected);
    br_card_strip(items);
    assert(!items[0].manual_rank);
    card_view.type=BR_SEARCH;
    strcpy(card_view.query,"Copper");
    card_reselect(&b);
    assert(items[0].title_id==3 && br_card_visible(items,b.count)==1);
    card_view=(BrCardView){0};
    card_reselect(&b);
    BrCards stale={0};
    assert(br_cards_open(&stale,"arrangement"));
    card_begin_move(&b);
    card_move_input(&b,HidNpadButton_Y);
    card_move_input(&b,HidNpadButton_A);
    assert(!order->rows && br_cards.count==1 && !memcmp(br_cards.rows,&saved,sizeof saved));
    assert(!br_card_order_save(&stale,NULL));
    br_cards_close(&stale);
    BrCardLocation dup[]={{7,0},{7,1}};
    assert(!br_card_order_save(&br_cards,&(BrCardOrder){dup,2,0}));
    // A card at the end of the last page must survive a complete rewrite.
    Entry *many=calloc(8192,sizeof *many);assert(many);
    for (unsigned i=0;i<8192;i++) many[i].title_id=8192-i;
    assert(br_card_order_begin(order,many,8192,8191));
    br_card_order_move(order,0);
    assert(br_card_order_save(&br_cards,order));
    assert(br_cards.count==8192 && br_card_get(&br_cards,1).position==1 && br_card_get(&br_cards,2).position==8192);
    br_card_order_end(order);
    // Two old hidden ranks collide. Fill the only two free slots, including
    // the last slot of a full catalog, without disturbing other titles.
    BrCard hidden=br_card_get(&br_cards,2);
    hidden.position=1;
    assert(br_card_put(&br_cards,&hidden));
    assert(br_card_order_begin(order,many,1,0) && br_card_order_save(&br_cards,order));
    assert(br_card_get(&br_cards,1).position==1 && br_card_get(&br_cards,8192).position==2);
    assert(br_card_get(&br_cards,2).position==8192 && !strcmp(br_card_get(&br_cards,2).collection,"Home"));
    br_card_order_end(order);
    free(many);
    br_cards_close(&br_cards);
    section_order();
    returning_favorite();
    small_view_large_library();
    puts("PASS ordered cards, XCI members, duplicate titles, new files, reset, filters, stale catalog, cancellation, full SD and 8192 titles");
}
