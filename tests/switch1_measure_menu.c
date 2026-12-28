// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include "direct_trace.h"
#include "overlay_design.h"
#include "switch1/direct_session_panel.h"
typedef uint32_t u32;
typedef uint64_t u64;
typedef int32_t s32;
typedef struct { int w,h; float s; } Canvas;
enum { A=1, B=2, LEFT=4, RIGHT=8, UP=16, DOWN=32, HidNpadButton_Y=64,
       HidNpadButton_A=A, HidNpadButton_B=B, MENU_SHOWN=9 };
static int nx2_compat=1, nx2_patch_count, finger;
int br_sidebar;
static u32 tx,ty;
static int ov_touch(u32 *x,u32 *y) { *x=tx; *y=ty; return finger; }
#include "measure_runtime.inc"

static int tap(int x,int y) {
    const s32 vis[]={0,0,1280,720};
    int redraw=0;
    tx=x; ty=y;
    assert(!menu_touch(vis,1,&redraw));
    finger=1;
    assert(!menu_touch(vis,1,&redraw));
    finger=0;
    return menu_touch(vis,1,&redraw);
}
static int notice_y,actions;
static void fill(void *ctx,int x,int y,int w,int h,u32 col) {
    if (notice_y) assert(y>=notice_y && y+h<=600);
}
static void label(void *ctx,int x,int y,int size,const char *s,u32 col,u32 bg) {
    if (!strcmp(s,"Start")) actions|=1;
    if (!strcmp(s,"Finish now")) actions|=2;
    if (!strcmp(s,"Back") && y<234) actions|=4;
}
static int width(int size,const char *s) { return (int)strlen(s)*size/2; }

int main(void) {
    BrPaint paint={NULL,1024,0,0,fill,label,width};
    for (br_sidebar=0;br_sidebar<=1;++br_sidebar) for (nx2_patch_count=0;nx2_patch_count<=1;++nx2_patch_count) {
        br_trace_begin(0,0);
        menu.c=(Canvas){br_sidebar?444:1280,720,1};
        menu.up=1;
        menu.page=menu.sel=0;
        layout(paint);
        assert(menu_rows()==5+nx2_patch_count && main_row(2)==ROW_VIEW && main_row(3)==ROW_MEASURE);
        assert(main_row(4)==(nx2_patch_count?ROW_PATCHES:ROWS_MAIN-1));
        notice_y=BR_MENU_TOP+menu_rows()*BR_MENU_STEP;
        br_session_panel(&paint,&(BrStats){0},BR_POOL_REFUSED,menu_rows(),br_sidebar);
        notice_y=0;
        const int x=bv_left(br_sidebar)+32;
        assert(press(tap(x,BR_MENU_TOP+3*BR_MENU_STEP+20))==1);
        assert(menu.page==PAGE_MEASURE && !menu.sel && menu_rows()==2);
        actions=0;
        layout(paint);
        assert(actions==5);
        assert(!tap(x,BR_MENU_TOP+BR_ROW_H) && !tap(x,234) && !tap(x,590));
        assert(!press(LEFT) && !press(RIGHT) && !br_measure_running());
        assert(press(DOWN)==1 && menu.sel==1 && press(A)==1);
        assert(menu.page==PAGE_MAIN && menu.sel==3);
        assert(press(A)==1 && press(B)==1 && menu.page==PAGE_MAIN && menu.sel==3);
        assert(press(A)==1 && press(tap(x,BR_MENU_TOP+20))==-1 && br_measure_running());
        br_trace_present(17);
        br_trace_present(37);
        br_measure_pause(true);
        menu.page=PAGE_MAIN;
        menu.sel=3;
        assert(press(A)==1 && menu.page==PAGE_MEASURE);
        actions=0;
        layout(paint);
        assert(actions==6);
        assert(press(A)==1 && !br_measure_running() && menu.page==PAGE_MEASURE);
        layout(paint);
        BrMeasureView result;
        assert(br_measure_view(&result) && result.latest.frames==1 && result.latest.elapsed==20);
        assert(press(tap(x,BR_MENU_TOP+BR_MENU_STEP+20))==1 && menu.page==PAGE_MAIN && menu.sel==3);
    }
    puts("PASS Switch 1 measurement menu, touch and pad, start, early finish, back and alert clearance");
}
