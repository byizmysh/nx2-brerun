#!/usr/bin/env python3
"""Replay Joy-Con samples and controller input through the real pointer adapter."""
import subprocess, tempfile
from pathlib import Path
src=Path(__file__).resolve().parents[1]/'src'
case=r'''
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include "library_pointer.h"
typedef uint64_t u64;
enum {SLOT_IDLE=0,HISTORY_NO_ACTION=0,DIALOG_SWITCH_SAVES=100,DIALOG_SAVE_HISTORY,DIALOG_STORAGE};
typedef struct { int unused; } PadState;
typedef struct { int dx,dy; } HidAnalogStickState;
typedef struct {
    int x,y,delta_x,delta_y,wheel_delta_y,side;
    unsigned buttons;
    bool active;
} PadPointer;
enum { PadPointerSide_Left=1,PadPointerSide_Right=2 };
enum { HidNpadButton_A=1,HidNpadButton_B=2,HidNpadButton_Y=4,HidNpadButton_Up=8,HidNpadButton_Down=16,
       HidNpadButton_L=32,HidNpadButton_ZL=64,HidNpadButton_R=128,HidNpadButton_ZR=256,
       HidNpadButton_StickLUp=512,HidNpadButton_StickLDown=1024,HidNpadButton_StickLLeft=2048,HidNpadButton_StickLRight=4096,
       HidNpadButton_StickRUp=8192,HidNpadButton_StickRDown=16384,HidNpadButton_StickRLeft=32768,HidNpadButton_StickRRight=65536 };
enum { DIALOG_NONE,DIALOG_OPTIONS,DIALOG_CARDS,DIALOG_SETTINGS,DIALOG_GLOBAL_SETTINGS,DIALOG_LANGUAGE,DIALOG_GLOBAL_LANGUAGE,
       DIALOG_GAME_FOLDER,DIALOG_PERFORMANCE,DIALOG_TRANSPORT,DIALOG_CONFIRM_GLOBAL,DIALOG_CONFIRM_SETTINGS };
enum { WIDTH=1920,HEIGHT=1080,GAME_COLUMNS=4,VIEW_LIBRARY=0,TEAL=2,BG=1,TEXT=3 };
typedef struct { unsigned dialog,page; u64 axes; } NavigationPage;
typedef struct {
    struct {unsigned phase;} slot_removal;
    bool storage_scan,storage_confirm,storage_verifying;
    struct {unsigned count,cursor;} *storage_review;
    unsigned dialog,view,library_column,game_setting,game_option,global_setting,selected;
    unsigned receive_row,perf_cursor;
    bool switch_saves_loading,history_menu,history_policy,history_loading,history_details;
    bool history_list_loading,history_list_failed;
    unsigned switch_save_count,switch_save_cursor,history_job,history_target,history_profile,history_cursor;
    struct {size_t count;} history_profiles,history;
    bool settings_exit,settings_discard,draft_paths,session_paths;
    struct { int language; } settings,global_settings;
    size_t count;
    struct { bool hidden; } items[4];
    struct { char path[8]; } launch_focus;
    int scroll,scroll_to;
} Browser;
#define BR_CARD_UI 1
typedef int Thread;
#include "release_ui.h"
enum { CARD_ARRANGE=4 };
static struct { bool running,reset_order; unsigned row,page,order; } card_tools;
static void br_card_order_move(unsigned *target,unsigned position) { *target=position; }
static unsigned card_row_count(void) { return 9; }
static BrHitMap hit_map;
static struct {bool busy;unsigned row;struct {unsigned count;} list;} folder_select;
static void folder_focus(unsigned i) {folder_select.row=i;}
static void select_entry(Browser *b,size_t i) { b->selected=i; }
static void padPointerUpdate(PadPointer *p,const PadState *s) {(void)p;(void)s;}
static unsigned padPointerGetButtons(const PadPointer *p) {return p->buttons;}
static uint32_t pixels[WIDTH*HEIGHT];
static unsigned rgba(unsigned c) { return c; }
#include "library_pointer.inc"
int main(void) {
    BrMouse m={0};
    BrMouseSample s={.active=true,.side=1,.buttons=1};
    assert(!br_pointer_read(&m,s,1,WIDTH,HEIGHT).click);
    s.dx=1;
    for (unsigned i=1;i<7;i++) assert(!br_pointer_read(&m,s,2+i,WIDTH,HEIGHT).redraw);
    s.dx=3;
    assert(br_pointer_read(&m,s,10,WIDTH,HEIGHT).moved && m.visible);
    s.dx=0;
    assert(!br_pointer_read(&m,s,11,WIDTH,HEIGHT).click);
    s.buttons=0; s.wheel=1;
    assert(br_pointer_read(&m,s,12,WIDTH,HEIGHT).step==-1);
    assert(br_pointer_read(&m,s,13,WIDTH,HEIGHT).step==0);
    assert(br_pointer_read(&m,s,350000012,WIDTH,HEIGHT).step==-1);
    s.wheel=0;
    br_pointer_read(&m,s,5000000013ULL,WIDTH,HEIGHT);
    assert(!m.visible);
    s.dx=INT_MIN; s.dy=INT_MAX;
    br_pointer_read(&m,s,5000000014ULL,WIDTH,HEIGHT);
    assert(m.x==0 && m.y==HEIGHT-1);
    paint_pointer(&m);
    s.x=WIDTH-1; s.y=0;
    br_pointer_read(&m,s,5000000015ULL,WIDTH,HEIGHT);
    assert(m.x==WIDTH-1 && !m.y);
    paint_pointer(&m);
    s.active=false;
    assert(br_pointer_read(&m,s,5000000016ULL,WIDTH,HEIGHT).redraw && !m.visible);
    BrPointer p={.ready=true,.pad={.side=2,.active=true}};
    Browser b={.count=4};
    NavigationPage page={.axes=8};
    HidAnalogStickState l={5,6},r={9,10};
    u64 held=0,pressed=0,now=0;
    bool dirty=false;
    hit_map.entries=b.items;
    hit_map.entry_count=b.count;
    br_bind(&hit_map,100,100,20,20,BR_HIT_ENTRY,2);
    assert(br_target(&hit_map,100,100) && br_target(&hit_map,119,119) && !br_target(&hit_map,120,110));
    #define POLL() pointer_input(&p,&b,NULL,page,true,++now,&held,&pressed,&l,&r,&dirty)
    assert(!POLL());
    p.pad.x=p.pad.y=110;
    assert(!POLL() && b.selected==2 && dirty);
    pressed=held=HidNpadButton_ZR;
    p.pad.buttons=1;
    assert(POLL()==HidNpadButton_A && !pressed && !held && l.dx==5 && !r.dx);
    assert(!POLL());
    p.pad.buttons=2;
    assert(POLL()==HidNpadButton_Y);
    p.pad.buttons=0; POLL();
    b.items[2].hidden=true;
    p.pad.buttons=1; assert(!POLL());
    p.pad.buttons=0; POLL();
    b.dialog=page.dialog=DIALOG_CARDS;
    p.pad.buttons=1; assert(!POLL()); // old frame
    p.pad.buttons=0; POLL();
    hit_map.dialog=DIALOG_CARDS;
    br_bind(&hit_map,100,100,20,20,BR_HIT_ROW,5);
    p.pad.buttons=1; assert(POLL()==HidNpadButton_A && card_tools.row==5);
    p.pad.buttons=0; POLL();
    card_tools.page=page.page=hit_map.page=CARD_ARRANGE;
    p.pad.buttons=1; assert(!POLL() && card_tools.order==5);
    p.pad.buttons=0; POLL();
    card_tools.reset_order=true;card_tools.order=3;
    p.pad.buttons=1; assert(!POLL() && card_tools.order==3);
    p.pad.buttons=0; POLL();
    card_tools.page=page.page=hit_map.page=0;
    card_tools.running=true;
    p.pad.buttons=1; assert(!POLL());
    p.pad.buttons=0; POLL();
    p.pad.buttons=2; assert(POLL()==HidNpadButton_B);
    BrHit target={.type=BR_HIT_ROW,.value=1};
    b.dialog=DIALOG_SWITCH_SAVES;b.switch_save_count=2;
    assert(pointer_menu_hit(&b,&target,true,&dirty)==HidNpadButton_A && b.switch_save_cursor==1);
    b.slot_removal.phase=1;
    assert(!pointer_menu_hit(&b,&target,true,&dirty));
    b.dialog=DIALOG_SAVE_HISTORY;b.history.count=2;
    assert(pointer_menu_hit(&b,&target,true,&dirty)==HidNpadButton_A && b.history_cursor==1);
    b.history_target=2;
    assert(!pointer_menu_hit(&b,&target,true,&dirty));
    b.history_target=0;b.history_details=true;b.history_profiles.count=2;
    assert(!pointer_menu_hit(&b,&target,true,&dirty) && b.history_profile==1);
    b.dialog=DIALOG_TRANSPORT;
    assert(pointer_menu_hit(&b,&target,true,&dirty)==HidNpadButton_A && b.receive_row==1);
    b.dialog=DIALOG_CONFIRM_GLOBAL;
    b.session_paths=true;
    assert(!pointer_menu_hit(&b,&target,true,&dirty) && !b.settings_discard);
    b.session_paths=false;
    assert(pointer_menu_hit(&b,&target,true,&dirty)==HidNpadButton_A && b.settings_discard);
    b.dialog=DIALOG_GAME_FOLDER;
    target.value=599;folder_select.list.count=600;
    folder_select.busy=true;
    assert(!pointer_menu_hit(&b,&target,true,&dirty));
    folder_select.busy=false;
    assert(pointer_menu_hit(&b,&target,true,&dirty)==HidNpadButton_A && folder_select.row==599);
    b.dialog=DIALOG_STORAGE;
    __typeof__(*b.storage_review) review={.count=9};
    b.storage_review=&review; target.value=8; dirty=false;
    assert(!pointer_menu_hit(&b,&target,true,&dirty) && dirty && review.cursor==8);
    b.storage_confirm=true; target.value=0; dirty=false;
    assert(!pointer_menu_hit(&b,&target,true,&dirty) && !dirty && review.cursor==8);
    b.dialog=DIALOG_PERFORMANCE;hit_map.global_row=13;
    target.value=10;
    assert(!pointer_menu_hit(&b,&target,false,&dirty) && !b.perf_cursor);
    assert(pointer_menu_hit(&b,&target,true,&dirty)==HidNpadButton_A && b.perf_cursor==10);
    target.value=13;
    assert(!pointer_menu_hit(&b,&target,true,&dirty) && b.perf_cursor==10);
    for(int i=0;i<200;i++) br_bind(&hit_map,0,0,10,10,BR_HIT_ROW,i);
    assert(hit_map.count==64);
    puts("PASS surface activation, bounds, fallback deltas, wheel debounce, stale frames, row clicks, controller isolation and disconnect");
}
'''
with tempfile.TemporaryDirectory() as d:
    p=Path(d)
    (p/'replay.c').write_text(case)
    subprocess.run(['cc','-std=c17','-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-no-pie','-I',src,'replay.c','-o','replay'],check=True,cwd=p)
    subprocess.run(['./replay'],check=True,cwd=p)
