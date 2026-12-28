// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include "direct_session_report.h"

enum { GAME_MENU_X=524, GAME_MENU_WIDTH=872, GAME_MENU_END=1396, GAME_MENU_BODY_Y=263,
       GAME_MENU_GROUP_GAP=12, GAME_MENU_ROW_STEP=60, MENU_ICON_CPU, DETAIL_TEXT,
       PANEL,MUTED,TEXT,TEAL,GOLD };
typedef struct { BrRun last_run; bool show_stream; uint64_t host_program_id; } Browser;
typedef int Entry;
static int last_y;
static const char *note;
static char labels[24][96],values[24][128];
static unsigned n;
static int text_width(const char *v,int scale) { (void)scale;return (int)strlen(v)*12; }
static void text(int x,int y,const char *s,unsigned color,int bg,int scale,int width) {
    (void)color; (void)bg;(void)scale;
    assert(n<24 && x>=GAME_MENU_X && x+width<=GAME_MENU_END+2);
    if (x==GAME_MENU_X) {
        assert(y>last_y && y<915);
        last_y=y;
        snprintf(labels[n],sizeof labels[n],"%s",s);
    } else {
        assert(last_y==y && x>GAME_MENU_X+320);
        snprintf(values[n],sizeof values[n],"%s",s);
        ++n;
    }
}
static void wrapped_title(int x,int y,const char *s,int f,int w) {
    (void)x;(void)s;(void)f;(void)w;
    note=s;
    assert(y+56<944);
}
static int menu_section(int y,const char *s) { (void)s;return y+34; }
static void game_menu_page(const char *s,const char *t,int f) { (void)s;(void)t;(void)f; }
static void game_menu_context(const char *s,int c,const char *v) { (void)s;(void)c;(void)v; }
static const char *display_name(const Entry *g) { (void)g;return "Example game"; }
static unsigned br_suggest(const Browser *b) { (void)b;return 0; }
#include "direct_session_ui.inc"
static void draw(Browser *b) {
    n=0;last_y=0;
    br_draw_run(b,NULL);
}
static const char *field(const char *label) {
    for (unsigned i=n;i>0;i--) if (!strcmp(label,labels[i-1])) return values[i-1];
    assert(!"Missing report field");
    return "";
}
int main(void) {
    Browser b={.show_stream=true};
    BrRun *r=&b.last_run;
    r->previous_p95=35;r->timing=256;
    draw(&b);
    assert(!strcmp(field("Longest read"),"No matching sample"));
    assert(!strcmp(field("Frame interval P95"),"256+ / 35 ms"));
    assert(!strcmp(field("Shader hit rate"),"No matching sample"));
    assert(!strcmp(field("Successful reads"),"Not observed"));
    r->read_errors=2;
    draw(&b);
    assert(!strcmp(field("Read errors"),"2"));
    assert(!strcmp(field("Comparison"),"Skipped after read errors"));
    r->read_errors=0;
    r->reads=5;r->read_us=870;r->read_bytes=1200;r->previous_worst=6;
    r->previous_hits=900;r->previous_misses=100;r->hits=9;r->misses=1;
    draw(&b);
    assert(!strcmp(field("Shader hit rate"),"90.0% / 90.0%"));
    assert(!strcmp(field("Longest read"),"<1 / 6 ms"));
    r->previous_p95=256;r->timing=30;
    r->hits=r->misses=UINT32_MAX;r->previous_hits=0;
    draw(&b);
    assert(!strcmp(field("Shader hit rate"),"50.0% / 0.0%"));
    assert(!strcmp(field("Frame interval P95"),"30 / 256+ ms"));
    r->previous_p95=0;r->read_errors=4;
    draw(&b);
    assert(!strcmp(field("Comparison"),"Skipped after read errors"));
    assert(!strcmp(field("Read errors"),"4"));
    assert(!strcmp(field("Longest read"),"<1 ms"));
    b.show_stream=false;r->classic=1;
    draw(&b);
    assert(!strcmp(field("Frame interval P95"),"30 ms  ·  0 slow"));
    for (unsigned classic=0;classic<=1;++classic) {
        r->classic=classic; r->display=1; r->power=BR_RUN_CHARGING|BR_RUN_RESTART;
        r->requested=40; r->active=0; r->hz=0; r->vrr=0; r->render=classic?720:0;
        draw(&b);
        assert(strstr(field("Profile"),"Charging"));
        assert(strstr(field("Requested"),"40 FPS"));
        if (classic) assert(strstr(field("Requested"),"720p unconfirmed"));
        assert(strstr(field("Restart required"),"Yes"));
        assert(strstr(field("Active limiter"),"Unconfirmed") && strstr(note,"unconfirmed"));
        r->active=41; r->hz=60;
        draw(&b);
        assert(strstr(field("Active limiter"),"40 FPS") && strstr(note,"does not divide"));
        r->vrr=1;
        draw(&b);
        assert(strstr(note,"Variable refresh"));
        r->vrr=0; r->hz=120; r->power=0;
        draw(&b);
        assert(strstr(field("Active limiter"),"120 Hz") && strstr(note,"even spacing"));
        assert(!strcmp(field("Restart required"),"No"));
    }
    puts("PASS power requests, confirmed limiter, 40 FPS spacing, VRR and missing refresh");
    puts("PASS comparable shader rates, sub-ms reads, P95 saturation and absent data");
}
