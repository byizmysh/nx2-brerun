// SPDX-License-Identifier: GPL-2.0-only
// Render the shared design from cached glyphs. The upload
// surface is write-only, including on 10-bit displays.
#include "font.h"
static void br_fill(BrPanel p,int x,int y,int w,int h,uint32_t ink) {
    if (x<0) w+=x,x=0;
    if (y<0) h+=y,y=0;
    if (x+w>(int)p.width) w=(int)p.width-x;
    if (y+h>(int)p.height) h=(int)p.height-y;
    if (w<=0 || h<=0) return;
    uint32_t pixel=br_pixel(p,ink);
    for (int j=0;j<h;++j) {
        unsigned row=p.flip?p.height-1-(y+j):(unsigned)(y+j);
        uint32_t *dst=p.pixels+row*(p.pitch?p.pitch:p.width);
        dst+=x;
        for (int i=0;i<w;++i) dst[i]=pixel;
    }
}

static uint32_t br_ink(uint32_t c,uint32_t bg,unsigned a) {
    uint32_t rgb=0;
    for (unsigned i=0;i<24;i+=8)
        rgb|=((((c>>i)&255)*a+((bg>>i)&255)*(15-a)+7)/15)<<i;
    return rgb;
}

static unsigned br_coverage(const unsigned char *p,int w,int h,int i,int j) {
    if (i<0 || j<0 || i>=w || j>=h) return 0;
    int k=j*w+i;
    return (p[k/2]>>((k&1)*4))&15;
}

// All captions are ASCII. The common glyphs start at space in each table.
static int br_print(BrPanel p,int x,int y,int size,const char *label,uint32_t color,uint32_t bg) {
    int face=size>=32 ? 46 : size>=22 ? 25 : 22;
    const unsigned char *table=iz_font+(face==46?FONT_BIG_OFFSET:face==25?FONT_FOOTER_OFFSET:FONT_DETAIL_OFFSET);
    int base=y+(size*17+10)/20, advance=0;
    for (;*label;++label) {
        unsigned ch=(unsigned char)*label;
        if (ch<32 || ch>126) continue;
        const unsigned char *entry=table+(ch-32)*FONT_RECORD;
        if (*entry!=ch) continue;
        if (!p.pixels) { advance+=entry[12]*size; continue; }
        uint32_t at;
        memcpy(&at,entry+4,sizeof at);
        const int ox=x+(advance+(int8_t)entry[8]*size+face/2)/face;
        const int bearing=(int8_t)entry[9]*size;
        const int oy=base+(bearing+(bearing<0?-face/2:face/2))/face;
        advance+=entry[12]*size;
        const int w=entry[10],h=entry[11];
        const unsigned char *alpha=iz_font+at;
        for (int j=0;j<(h*size+face-1)/face;++j) {
            int v=(j*256+128)*face/size-128, sy=v>>8, fy=v&255;
            for (int i=0;i<(w*size+face-1)/face;++i) {
                int u=(i*256+128)*face/size-128, sx=u>>8, fx=u&255;
                unsigned top=br_coverage(alpha,w,h,sx,sy)*(256-fx)+br_coverage(alpha,w,h,sx+1,sy)*fx;
                unsigned below=br_coverage(alpha,w,h,sx,sy+1)*(256-fx)+br_coverage(alpha,w,h,sx+1,sy+1)*fx;
                unsigned a=(top*(256-fy)+below*fy+32768)>>16;
                if (a) br_dot(p,ox+i,oy+j,br_ink(color,bg,a));
            }
        }
    }
    return x+(advance+face/2)/face;
}

static int br_text_width(int size,const char *label) {
    return br_print((BrPanel){0},0,0,size,label,0,0);
}

static void br_span(void *ctx,int x,int y,int w,int h,uint32_t ink) {
    br_fill(*(BrPanel *)ctx,x,y,w,h,ink);
}
static void br_caption(void *ctx,int x,int y,int size,const char *label,uint32_t ink,uint32_t bg) {
    br_print(*(BrPanel *)ctx,x,y,size,label,ink,bg);
}
static BrStats br_stats(const BrMeter *m,unsigned width,unsigned height) {
    BrStats s={.fps=m->valid?m->fps:0,.ms=m->valid?m->frame_ms:0,.memory=m->memory_mib,
        .used=m->graphics_mib,.limit=m->graphics_limit,.width=width,.height=height,
        .system_w=iz_hud_display_w,.system_h=iz_hud_display_h};
    s.timing=br_trace_metrics();
    for(int i=0;i<60;i++) s.history[i]=m->history[(m->cursor+i)%60];
    return s;
}
static void br_render_panel(BrPanel p,const BrMeter *m,unsigned width,unsigned height,bool graphics) {
    BrPaint paint={&p,1024,0,0,br_span,br_caption,br_text_width};
    BrStats s=br_stats(m,width,height);
    bv_panel(&paint,&s,p.width,p.height,graphics);
}

static void br_screen(BrPanel p,const BrMenu *m,const BrMeter *meter,int width,int height) {
    static const char *const labels[BR_END]={
        "Performance HUD","Graphics","Overlay settings","Measure 30 s","IPS patches","Resume game",
        [BR_MODE_ROW]="Display mode","Opacity","Position","Menu layout","Compact data","Back",
        [BR_CAP]="Frame limit","Console mode","Back"};
    static const char *const hint[BR_END]={
        "Show or hide metrics for this session.","Adjust FPS and console mode.",
        "Change the view, position and layout.","Compare two gameplay samples.","Changes apply at the next launch.","Return to the game.",
        [BR_MODE_ROW]="Change the panel during play.","Adjust the panel background only.",
        "Move the panel to another corner.","Change the settings layout.",
        "Choose the Compact view readout.","Return to the main menu.",
        [BR_CAP]="Cap FPS without forcing extra frames.","Some games read this only at startup.","Return to the main menu."};
    static const char *const modes[]={"FPS","Compact","Graphs","Full"};
    static const char *const corners[]={"Top left","Top right","Bottom right","Bottom left"};
    static const char *const console[]={"System","Handheld","Docked"};
    const char *opacity=m->opacity==100?"Solid":m->opacity==75?"75%":m->opacity==50?"50%":"25%";
    static const char *const limits[]={"Off","30 FPS","40 FPS","60 FPS","90 FPS","120 FPS"};
    char measure_status[24];
    const char *values[BR_END]={"",">",">",bv_measure_status(measure_status,0),">","",
        [BR_MODE_ROW]=modes[m->mode-1],m->can_blend?opacity:"Solid only",corners[m->corner],
        m->sidebar?"Sidebar":"Full screen",m->graphics?"Graphics":"Process","",
        [BR_CAP]=limits[m->cap],m->can_mode?console[m->console]:"Unavailable",""};
    const int base=m->sidebar?BR_SIDE_W:1280;
    int scale=(int)p.width*1024/base;
    if (scale>(int)p.height*1024/720) scale=(int)p.height*1024/720;
    if(scale<1) return;
    BrPaint paint={&p,scale,((int)p.width-base*scale/1024)/2,((int)p.height-720*scale/1024)/2,
                   br_span,br_caption,br_text_width};
    BrStats s=br_stats(meter,width,height);
    br_fill(p,0,0,p.width,p.height,BR_BG);
    if (m->page==BR_TEST_PAGE) {
        bv_header(&paint,&s,"Measure 30 s",m->sidebar,0);
        bv_row(&paint,m->sidebar,0,br_measure_running()?"Finish now":"Start","",-1,m->row==BR_START_TEST,false,false);
        bv_row(&paint,m->sidebar,1,"Back","",-1,m->row==BR_TEST_BACK,false,false);
        bv_measure_panel(&paint,m->sidebar,0);
        bv_footer(&paint,m->sidebar,m->row==BR_TEST_BACK?"Return to the main menu.":
            br_measure_running()?"Stop early and keep the readings.":"Resume play for 30 seconds.",0);
        return;
    }
    if(m->page==BR_PATCH_PAGE) {
        bv_header(&paint,&s,"IPS patches",m->sidebar,0);
        const unsigned count=br_count(m),visible=br_patch_visible(m);
        const char *help="Changes apply at the next launch.";
        for(unsigned j=0;j<count;++j) {
            const int i=(int)(m->patch_offset+j);
            const bool more=j>=visible,active=m->row==BR_END+j;
            const char *title=more?(j+1==count?"Back":"Next page"):iz_ips_name(i);
            const char *value="";
            int sw=-1;
            if(!more) {
                if(iz_ips_busy(i)) value="Saving...";
                else if(iz_ips_failed(i)) {
                    value="Not saved";
                    if(active) help="Check conflicts and the SD card.";
                } else {
                    value=iz_ips_live_value(i);
                    if(!value) sw=0;
                }
            }
            bv_row(&paint,m->sidebar,j,title,value,sw,active,false,false);
        }
        bv_footer(&paint,m->sidebar,help,0);
        return;
    }
    bv_header(&paint,&s,m->page==BR_GRAPHICS_PAGE?"Graphics":m->page==BR_VIEW_PAGE?"Overlay settings":"In-game menu",m->sidebar,0);
    for (unsigned pos=0;pos<br_count(m);pos++) {
        unsigned i=br_first(m)+pos;
        if(i==BR_PATCHES && !iz_ips_count()) i=BR_RESUME;
        bv_row(&paint,m->sidebar,pos,labels[i],values[i],i==BR_VISIBILITY?!m->hidden:-1,
               br_first(m)+pos==m->row,i==BR_CONSOLE || i==BR_CAP,
               (i==BR_CONSOLE&&!m->can_mode) || (i==BR_OPACITY&&!m->can_blend));
    }
    if(m->page==BR_GRAPHICS_PAGE) {
        const int x=bv_left(m->sidebar), span=bv_span(m->sidebar);
        const int y=BR_MENU_TOP+3*BR_MENU_STEP;
        bv_box(&paint,x,y,span,114,12,BR_PANEL,BR_BG);
        bv_text(&paint,x+16,y+26,span-32,18,"Experimental settings",BR_GOLD,BR_PANEL,0);
        bv_text(&paint,x+16,y+60,span-32,16,"A frame limit can reduce FPS.",BR_WHITE,BR_PANEL,0);
        bv_text(&paint,x+16,y+88,span-32,16,"The game manages its own buffers.",BR_DIM,BR_PANEL,0);
    }
    bv_footer(&paint,m->sidebar,hint[m->row==br_resume()?BR_RESUME:m->row],m->row==BR_CAP || m->row==BR_CONSOLE);
}
