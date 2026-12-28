#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Drive library gestures through the same hit map and selected entry as the UI."""
from pathlib import Path
import subprocess
import tempfile

root=Path(__file__).resolve().parents[1]
case=r'''
#include <assert.h>
#include <stdio.h>
#include "library_pointer.h"
typedef uint64_t u64;
enum {SLOT_IDLE=0,HISTORY_NO_ACTION=0,DIALOG_SWITCH_SAVES=100,DIALOG_SAVE_HISTORY,DIALOG_STORAGE};
typedef struct { unsigned finger_id,x,y; } HidTouchState;
typedef struct { int count; HidTouchState touches[16]; } HidTouchScreenState;
typedef struct {
    struct {unsigned phase;} slot_removal;
    bool storage_scan,storage_confirm,storage_verifying;
    struct {unsigned count,cursor;} *storage_review;
    unsigned dialog,view,library_column;
    size_t count,selected;
    struct { bool hidden; } items[12];
    struct { char path[8]; } launch_focus;
    int scroll,scroll_to;
    bool scanning;
} Browser;
enum { WIDTH=1920, HEIGHT=1080, DIALOG_NONE=0, VIEW_LIBRARY=1, GAME_COLUMNS=4,
       HidNpadButton_A=1,HidNpadButton_L=2,HidNpadButton_R=4,HidNpadButton_Up=8,HidNpadButton_Down=16,
       HidNpadButton_X=32,HidNpadButton_StickL=64,HidNpadButton_ZR=128 };
enum { DIALOG_OPTIONS=10,DIALOG_CARDS,DIALOG_SETTINGS,DIALOG_GLOBAL_SETTINGS,DIALOG_LANGUAGE,
       DIALOG_GLOBAL_LANGUAGE,DIALOG_GAME_FOLDER,DIALOG_PERFORMANCE,DIALOG_TRANSPORT,DIALOG_CONFIRM_GLOBAL,
       DIALOG_CONFIRM_SETTINGS,DIALOG_USB_TRANSFER,DIALOG_TRANSFER };
static unsigned clicked;
static u64 pointer_menu_hit(Browser *b,const BrHit *hit,bool click,bool *dirty) {
    assert(b && click && dirty);
    clicked=hit->value;
    return HidNpadButton_A;
}
static HidTouchScreenState touch;
static BrHitMap hit_map;
static void select_entry(Browser *b,size_t i) { b->selected=i; }
#ifndef __SWITCH2__
static bool activated;
#define hidGetSharedmemAddr() 1
#define appletGetAppletResourceUserId() 1
#define serviceDispatchIn(a,b,c,...) ((void)(c),activated?0:1)
#define R_SUCCEEDED(rc) ((rc)==0)
static int hidGetTouchScreenStates(HidTouchScreenState *state,size_t count) {
    assert(count==1);
    *state=touch;
    return 1;
}
#else
#include <switch.h>
#endif
#include "library_touch.inc"
int main(void) {
    BrLibraryTouch t={0};
    Browser b={.count=12,.view=VIEW_LIBRARY};
    hit_map=(BrHitMap){.page=VIEW_LIBRARY,.entries=b.items,.entry_count=12};
    br_bind(&hit_map,120,150,180,240,BR_HIT_ENTRY,5);
    br_bind(&hit_map,1200,840,200,60,BR_HIT_KEY,HidNpadButton_A);
    br_bind(&hit_map,120,720,170,240,BR_HIT_ENTRY,8);
    bool dirty=false;
    u64 now=0;
    #define POLL(count_,x_,y_) (touch=(HidTouchScreenState){.count=count_,.touches={{1,x_,y_}}}, \
         library_touch_input(&t,&b,true,++now,&dirty))
    #define UP() POLL(0,0,0)
    assert(!UP() && !t.ready);
    t=(BrLibraryTouch){0};
    activated=true;
    assert(!POLL(1,99,111) && !UP() && !b.selected);
    assert(!POLL(1,99,111) && !POLL(1,103,111) && !UP());
    assert(b.selected==5 && b.library_column==1 && dirty);
    assert(!POLL(1,99,111) && !POLL(1,206,111) && UP()==HidNpadButton_L);
    assert(!POLL(1,860,500) && !POLL(1,620,500) && UP()==HidNpadButton_R);
    assert(!POLL(1,99,111) && !POLL(1,99,220) && UP()==HidNpadButton_L);
    assert(!POLL(1,99,500) && !UP() && b.selected==8);
    assert(!POLL(1,870,580) && UP()==HidNpadButton_A && !UP());
    assert(!POLL(1,870,580) && !POLL(1,680,580) && !UP());
    assert(!POLL(1,870,580) && !POLL(1,839,580) && !POLL(1,870,580) && !UP());
    assert(!POLL(1,870,580) && !POLL(2,870,580) && !POLL(1,870,580) && !UP());
    assert(!POLL(1,870,580));
    b.selected=1;
    assert(!UP() && !UP());
    assert(!POLL(1,870,580));
    now+=1000000000;
    assert(!UP() && !UP());
    assert(!POLL(1,870,580));
    b.dialog=2;
    assert(!UP());
    b.dialog=0;
    assert(!POLL(1,870,580) && !UP());
    b.items[5].hidden=true;
    assert(!POLL(1,99,111) && !UP() && b.selected==1);
    assert(!POLL(1,870,580));
    hit_map.entry_count=0;
    assert(!UP());
    hit_map=(BrHitMap){.page=VIEW_LIBRARY,.entries=b.items,.entry_count=b.count};
    br_bind(&hit_map,0,0,1000,400,BR_HIT_KEY,HidNpadButton_StickL);
    assert(!UP() && !POLL(1,99,111) && UP()==HidNpadButton_StickL);
    hit_map.items[0].value=HidNpadButton_ZR;
    assert(!POLL(1,99,111) && UP()==HidNpadButton_ZR);
    hit_map.items[0].value=HidNpadButton_X;
    assert(!POLL(1,99,111) && UP()==HidNpadButton_X);
    hit_map=(BrHitMap){.dialog=DIALOG_GAME_FOLDER};
    b.dialog=DIALOG_GAME_FOLDER;
    br_bind(&hit_map,0,0,1000,400,BR_HIT_ROW,599);
    assert(!UP() && !POLL(1,99,111) && UP()==HidNpadButton_A && clicked==599);
    assert(!POLL(1,270,111) && !POLL(1,150,111) && UP()==HidNpadButton_R);
    assert(!POLL(1,99,111));
    hit_map.dialog=b.dialog=DIALOG_TRANSPORT;
    assert(!UP() && !UP());
    assert(!POLL(1,270,111));
    ++hit_map.page;
    assert(!UP() && !UP());
    hit_map.dialog=b.dialog=DIALOG_USB_TRANSFER;
    assert(!POLL(1,270,400) && !POLL(1,270,150) && UP()==HidNpadButton_Down);
    hit_map.dialog=b.dialog=DIALOG_STORAGE;hit_map.page=1;
    assert(!UP() && !POLL(1,270,400) && !POLL(1,270,150) && UP()==HidNpadButton_R);
    assert(!POLL(1,120,400) && !POLL(1,270,400) && UP()==HidNpadButton_L);
    b.storage_confirm=true;
    assert(!POLL(1,99,111) && !UP());
    b.storage_confirm=false;
    hit_map.dialog=b.dialog=DIALOG_SAVE_HISTORY;hit_map.page=6;
    assert(!UP() && !POLL(1,270,400) && !POLL(1,270,150) && UP()==HidNpadButton_Down);
    assert(!POLL(1,270,400) && !POLL(1,120,400) && UP()==HidNpadButton_R);
    assert(!POLL(1,120,400) && !POLL(1,270,400) && UP()==HidNpadButton_L);
    hit_map.page=5;
    assert(!POLL(1,120,400) && !POLL(1,270,400) && !UP());
    hit_map.page=3;
    assert(!POLL(1,99,111) && !UP());
    hit_map.dialog=b.dialog=DIALOG_SWITCH_SAVES;
    b.slot_removal.phase=1;
    assert(!POLL(1,99,111) && !UP());
    hit_map.dialog=b.dialog=199;
    assert(!POLL(1,99,111) && !UP());
    puts("PASS touch activation, tap, Play, swipe, held/multiple fingers and stale targets");
}
'''
with tempfile.TemporaryDirectory() as d:
    p=Path(d)
    (p/'touch.c').write_text(case)
    subprocess.run(['cc','-std=c17','-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-no-pie','-I',root/'src','touch.c','-o','touch'],check=True,cwd=p)
    subprocess.run(['./touch'],check=True,cwd=p)
