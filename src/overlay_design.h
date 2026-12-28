// SPDX-License-Identifier: MIT
// Shared composition in 720p units. Each Direct runtime supplies its own
// pixel conversion and glyph atlas. Neither needs to read the upload page.
#pragma once
#include "overlay_surface.h"
#include <stdio.h>
enum {
    BR_BG=0x0d1421, BR_PANEL=0x131d30, BR_CARD=0x1b2940, BR_LINE=0x34445c,
    BR_ACTIVE=0x294357, BR_WHITE=0xf4f7fc, BR_TEAL=0x8ce8d7, BR_DIM=0xb1bed1,
    BR_GOLD=0xeac079, BR_BLUE=0x8bbde7, BR_GREEN=0x70dba3, BR_RED=0xf48385,
    BR_MENU_LEFT=470, BR_MENU_RIGHT=44, BR_MENU_TOP=120,
    BR_INSET=16, BR_GAP=6, BR_ROW_H=48, BR_MENU_STEP=BR_ROW_H+BR_GAP, BR_KEYS_Y=656
};
typedef struct {
    void *ctx;
    int scale, ox, oy;
    void (*fill)(void *,int,int,int,int,uint32_t);
    void (*label)(void *,int,int,int,const char *,uint32_t,uint32_t);
    int (*measure)(int,const char *);
} BrPaint;
typedef struct {
    unsigned timing, fps, ms, memory, used, limit, width, height, system_w, system_h;
    int cpu,gpu,classic,needs_power;
    unsigned history[60],cpu_line[60],gpu_line[60];
    const char *mode;
} BrStats;

// Drawing and touch input share half-open bounds, including the gutters.
static inline int bv_left(int side) { return side?BR_INSET:BR_MENU_LEFT; }
static inline int bv_span(int side) {
    return side?BR_SIDE_W-2*BR_INSET:BR_REF_W-BR_MENU_LEFT-BR_MENU_RIGHT;
}
static inline int bv_key_x(int side,int i) {
    return bv_left(side)+(bv_span(side)+BR_GAP)*i/3;
}
static inline int bv_key_hit(int side,int x,int y) {
    if(y>=BR_KEYS_Y && y<BR_KEYS_Y+BR_ROW_H)
        for(int i=0;i<3;i++)
            if(x>=bv_key_x(side,i) && x<bv_key_x(side,i+1)-BR_GAP) return i;
    return -1;
}
static inline int bv_px(const BrPaint *p,int n) { return (n*p->scale+512)/1024; }
static inline uint32_t bv_mix(uint32_t under,uint32_t ink,unsigned a) {
    uint32_t out=0;
    for (int i=0;i<24;i+=8)
        out|=((((ink>>i)&255)*a+((under>>i)&255)*(16-a)+8)/16)<<i;
    return out;
}
static inline void bv_fill(BrPaint *p,int x,int y,int w,int h,uint32_t col) {
    int u=bv_px(p,x),v=bv_px(p,y),dw=bv_px(p,x+w)-u,dh=bv_px(p,y+h)-v;
    if (w>0 && h>0) p->fill(p->ctx,p->ox+u,p->oy+v,dw?dw:1,dh?dh:1,col);
}
// Cover only the narrow boundary with subpixel samples. Large solid areas
// are spans, so enabling smoothing does not multiply the full frame cost.
static inline void bv_box(BrPaint *p,int x,int y,int w,int h,int radius,uint32_t ink,uint32_t bg) {
    if (w<=0 || h<=0) return;
    int l=bv_px(p,x), t=bv_px(p,y), width=bv_px(p,x+w)-l,height=bv_px(p,y+h)-t;
    int r=bv_px(p,radius);
    if (r>width/2) r=width/2;
    if (r>height/2) r=height/2;
    if (!r) { bv_fill(p,x,y,w,h,ink); return; }
    l+=p->ox;t+=p->oy;
    if (height>2*r) p->fill(p->ctx,l,t+r,width,height-2*r,ink);
    for(int j=0;j<r;j++) {
        int i=0,dy=r-j,rr=r*r;
        while(i<r && (r-i)*(r-i)+dy*dy>rr) {
            int dx=r-i;
            if ((dx-1)*(dx-1)+(dy-1)*(dy-1)<rr) {
                unsigned n=0;
                for(int v=1;v<8;v+=2) for(int u=1;u<8;u+=2)
                    n+=(8*dx-u)*(8*dx-u)+(8*dy-v)*(8*dy-v)<=64*rr;
                if(n) {
                    uint32_t col=bv_mix(bg,ink,n);
                    for(int k=0;k<2;k++) {
                        int row=k?t+height-1-j:t+j;
                        p->fill(p->ctx,l+i,row,1,1,col);
                        p->fill(p->ctx,l+width-1-i,row,1,1,col);
                    }
                }
            }
            i++;
        }
        if(width>2*i) {
            p->fill(p->ctx,l+i,t+j,width-2*i,1,ink);
            p->fill(p->ctx,l+i,t+height-1-j,width-2*i,1,ink);
        }
    }
}
static inline void bv_text(BrPaint *p,int x,int y,int space,int size,const char *s,
                           uint32_t color,uint32_t bg,int align) {
    if (!s || !*s || space<=0) return;
    int sz=bv_px(p,size),room=bv_px(p,space);
    while(sz>1 && p->measure(sz,s)>room) --sz;
    int offset=align?(room-p->measure(sz,s))/align:0;
    p->label(p->ctx,p->ox+bv_px(p,x)+offset,p->oy+bv_px(p,y)-sz/2,sz,s,color,bg);
}
static inline char *bv_num(char *end,unsigned n) {
    char v[10]; int i=0;
    do {v[i++]=(char)('0'+n%10); n/=10;} while (n);
    while(i) *end++=v[--i];
    *end=0;
    return end;
}
static inline void bv_number(BrPaint *p,int x,int y,int w,int size,int n,const char *unit,uint32_t col,int align) {
    char buf[32]="--";
    if (n>=0) {
        char *e=bv_num(buf,(unsigned)n);
        while(*unit && e<buf+31) *e++=*unit++;
        *e=0;
    }
    bv_text(p,x,y,w,size,buf,n>=0?col:BR_DIM,BR_PANEL,align);
}
static inline void bv_value(BrPaint *p,int x,int y,int w,int size,int n,const char *unit,uint32_t col) {
    bv_number(p,x,y,w,size,n,unit,col,1);
}
static inline uint32_t bv_rate(unsigned n) { return !n?BR_DIM:n<25?BR_RED:n<50?BR_GOLD:BR_GREEN; }
static inline uint32_t bv_load(unsigned n) { return n>=90?BR_RED:n>=75?BR_GOLD:BR_GREEN; }
static inline void bv_icon(BrPaint *p,int x,int y,int kind,uint32_t col) {
    if (kind==0) {
        for(int i=0;i<3;i++) bv_box(p,x+6*i,y+11-5*i,4,6+5*i,2,col,BR_PANEL);
    } else if (kind==1) {
        bv_box(p,x+2,y+2,14,14,3,col,BR_PANEL);
        bv_box(p,x+4,y+4,10,10,2,BR_PANEL,col);
        bv_fill(p,x+7,y+7,4,4,col);
        for(int i=4;i<=12;i+=4) {
            bv_fill(p,x+i,y-1,2,3,col);bv_fill(p,x+i,y+16,2,3,col);
            bv_fill(p,x-1,y+i,3,2,col);bv_fill(p,x+16,y+i,3,2,col);
        }
    } else if(kind==2) {
        bv_box(p,x,y+1,19,13,3,col,BR_PANEL);
        bv_box(p,x+2,y+3,15,9,1,BR_PANEL,col);
        bv_fill(p,x+8,y+14,3,2,col);bv_fill(p,x+5,y+16,9,2,col);
    } else {
        bv_box(p,x,y,18,18,9,col,BR_PANEL);bv_box(p,x+2,y+2,14,14,7,BR_PANEL,col);
        bv_fill(p,x+8,y+4,2,6,col);bv_fill(p,x+8,y+9,5,2,col);
    }
}
static inline void bv_graph(BrPaint *p,const unsigned *line,int x,int y,int w,int h,int percent) {
    unsigned peak=percent?100:60;
    if (!percent) for(int i=0;i<60;i++) if(line[i]>peak) peak=line[i]>120?120:line[i];
    bv_fill(p,x,y+h,w,1,BR_LINE);
    bv_fill(p,x,y+h/2,w,1,BR_CARD);
    for(int i=0;i<60;i++) {
        unsigned n=line[i];
        if(!n || (percent && n>100)) continue;
        int bar=n>=peak?h:(int)((n*h+peak-1)/peak);
        bv_fill(p,x+i*w/60,y+h-bar,(i+1)*w/60-i*w/60-1,bar,percent?bv_load(n):bv_rate(n));
    }
}
static inline void bv_size(BrPaint *p,int x,int y,int span,unsigned w,unsigned h) {
    char text[32]="--";
    if(w && h) {char *e=bv_num(text,w); *e++=' ';*e++='x';*e++=' ';bv_num(e,h);}
    bv_text(p,x,y,span,17,text,BR_WHITE,BR_PANEL,1);
}
static inline void bv_pool_bar(BrPaint *p,const BrStats *s,int x,int y,int width,int bar_y) {
    char text[36]="--";
    if(s->limit) {
        char *e=bv_num(text,s->used);*e++=' '; *e++='/'; *e++=' ';e=bv_num(e,s->limit);
        *e++=' ';*e++='M';*e++='i';*e++='B'; *e=0;
    }
    bv_text(p,x,y,110,16,"Graphics pool",BR_DIM,BR_PANEL,0);
    bv_text(p,x+114,y,width-114,17,text,BR_WHITE,BR_PANEL,1);
    bv_box(p,x,bar_y,width,6,3,BR_LINE,BR_PANEL);
    if(s->limit) {
        unsigned pct=s->used>=s->limit?100:s->used*100/s->limit;
        bv_box(p,x,bar_y,width*pct/100,6,3,bv_load(pct),BR_LINE);
    }
}
static inline void bv_pool(BrPaint *p,const BrStats *s,int x,int y,int width) {
    bv_pool_bar(p,s,x,y,width,y+19);
}
static inline void bv_stat(BrPaint *p,const BrStats *s,int x,int y,int w,int index,int gfx) {
    const char *label=index==0?"FPS":index==1?(s->classic?"CPU":"Time"):s->classic?"GPU":gfx?"GFX":"RAM";
    int n=index==0?(int)s->fps:index==1?(s->classic?s->cpu:(int)s->ms):s->classic?s->gpu:(int)(gfx?s->used:s->memory);
    if((!index && !n) || (!s->classic && index && !n)) n=-1;
    const char *unit=!index?"":s->classic?"%":index==1?" ms":" MiB";
    bv_icon(p,x,y-9,!s->classic && index==1?3:index,index==1?BR_BLUE:BR_TEAL);
    const int body=index==1 && !s->classic?70:62;
    bv_text(p,x+24,y,body-28,16,label,BR_WHITE,BR_PANEL,0);
    bv_value(p,x+body,y,w-body,17,n,unit,!index?bv_rate(s->fps):s->classic?bv_load((unsigned)n):BR_WHITE);
}
static inline void bv_strip(BrPaint *p,const BrStats *s,int x,int y,int span,int gfx) {
    int k=span/3;
    for (int i=0;i<3;i++) {
        int left=i*k, right=i==2?span:(i+1)*k;
        if(!s->classic) {
            left-=i?22:0;
            right-=i==2?0:22;
        }
        if(i) bv_fill(p,x+left,y-10,1,20,BR_LINE);
        bv_stat(p,s,x+left+8,y,right-left-16,i,gfx);
    }
}
static inline void bv_sensors(BrPaint *p,const BrStats *s) {
#if defined(__SWITCH2__) || defined(BR_HUD_SENSOR_TEST)
    extern uint64_t br_sensor_get(void);
    const uint64_t live=br_sensor_get();
#else
    const uint64_t live=0;
#endif
    const unsigned cable=(live>>16)&3, battery=live&255, temp=(live>>8)&255;
    const int speed=(int)(live>>32)-1;
    const unsigned minutes=(live>>18)&2047;
    bv_fill(p,16,302,268,1,BR_LINE);
    for(int i=0;i<3;i++) {
        const int x=16+89*i;
        if(i) bv_fill(p,x,311,1,32,BR_LINE);
        const char *label=i==0?(cable==2?"Plugged in":cable==1?"Battery":"Power"):i==1?"Case temp":"Read speed";
        char estimate[24];
        if (!i && minutes && cable==1) {
            estimate[0]='~';
            char *end=bv_num(estimate+1,minutes/60);
            *end++='h'; *end++=' ';
            end=bv_num(end,minutes%60);
            *end++='m'; *end=0;
            label=estimate;
        }
        if (!i && s->needs_power) label="Plug in";
        bv_text(p,x+3,315,83,13,label,!i && s->needs_power?BR_GOLD:BR_DIM,BR_PANEL,2);
        const int value=i==0?(int)battery-1:i==1?(int)temp-1:speed;
        const uint32_t col=i?BR_WHITE:battery<=16?BR_GOLD:cable==2?BR_TEAL:BR_WHITE;
        bv_number(p,x+3,335,83,15,value,!i?"%":i==1?" C":" MiB/s",col,2);
    }
}
// One set of rows for the live HUD and its full-screen counterpart.
#ifdef BR_MEASURE_API
static inline const char *bv_measure_status(char text[24],int classic) {
    unsigned left=br_measure_badge();
    if (left>30) return "Test done";
    if (!left) return br_measure_running()?"Starting":br_measure_ready()?"Results":">";
    BrMeasureText t={text,24};
    br_mtext(&t,classic?"Paused  ":"Test  ");
    br_mnum(&t,left); br_mtext(&t," s");
    return text;
}
#endif
static inline void bv_performance(BrPaint *p,const BrStats *s,int full) {
    bv_icon(p,16,14,0,BR_TEAL);
    bv_text(p,40,23,41,16,"FPS",BR_WHITE,BR_PANEL,0);
    bv_value(p,83,23,57,20,s->fps?(int)s->fps:-1,"",bv_rate(s->fps));
    bv_fill(p,150,13,1,20,BR_LINE);
    bv_icon(p,160,14,3,BR_BLUE);
    bv_text(p,184,23,40,16,"Time",BR_WHITE,BR_PANEL,0);
    bv_value(p,227,23,57,18,s->ms?(int)s->ms:-1," ms",BR_WHITE);
    bv_fill(p,16,43,268,1,BR_LINE);
    bv_text(p,16,59,150,16,"FPS history",BR_TEAL,BR_PANEL,0);
    const char *period="30 seconds";
    uint32_t period_color=BR_DIM;
#ifdef BR_MEASURE_API
    char status[24];
    if (br_measure_badge()) { period=bv_measure_status(status,0); period_color=BR_TEAL; }
#endif
    bv_text(p,168,59,116,15,period,period_color,BR_PANEL,1);
    bv_graph(p,s->history,16,73,268,full?29:71,0);
    const int t=full?122:164;
    const unsigned p95=s->timing&65535,slow=s->timing>>16;
    bv_text(p,16,t,41,15,"P95",BR_DIM,BR_PANEL,0);
    bv_value(p,58,t,82,15,p95?(int)p95:-1,p95==256?"+ ms":" ms",BR_WHITE);
    bv_fill(p,150,t-8,1,16,BR_LINE);
    bv_text(p,160,t,76,15,"Slow / 10s",BR_DIM,BR_PANEL,0);
    bv_value(p,238,t,46,15,p95?(int)slow:-1,"",slow?BR_GOLD:BR_GREEN);
    bv_fill(p,16,t+17,268,1,BR_LINE);
    if(s->classic) {
        for(int i=0;i<2;++i) {
            const int y=full?156+24*i:201+32*i;
            bv_icon(p,16,y-9,i+1,i?BR_TEAL:BR_BLUE);
            bv_text(p,40,y,40,16,i?"GPU":"CPU",BR_WHITE,BR_PANEL,0);
            bv_graph(p,i?s->gpu_line:s->cpu_line,86,y-9,136,18,1);
            int n=i?s->gpu:s->cpu;
            bv_value(p,226,y,58,17,n,"%",bv_load((unsigned)n));
        }
        if(!full) return;
    }
    const int ram=s->classic?205:full?163:199;
    const int pool=s->classic?229:full?192:226;
    bv_text(p,16,ram,110,16,"Process RAM",BR_DIM,BR_PANEL,0);
    bv_value(p,130,ram,154,17,s->memory?(int)s->memory:-1," MiB",BR_WHITE);
    bv_pool_bar(p,s,16,pool,268,pool+15);
    if(!full) return;
    const int buffer=s->classic?266:239;
    bv_text(p,16,buffer,117,16,"Game buffer",BR_DIM,BR_PANEL,0);
    bv_size(p,137,buffer,147,s->width,s->height);
    if(s->classic) {
        bv_text(p,16,288,108,16,"Console mode",BR_DIM,BR_PANEL,0);
        bv_text(p,130,288,154,16,s->mode,BR_WHITE,BR_PANEL,1);
    } else {
        bv_text(p,16,272,117,16,"System display",BR_DIM,BR_PANEL,0);
        bv_size(p,137,272,147,s->system_w,s->system_h);
    }
    bv_sensors(p,s);
}
static inline void bv_panel(BrPaint *p,const BrStats *s,int w,int h,int gfx) {
    bv_fill(p,0,0,w,h,BR_PANEL);
    if(w<=BR_FPS_W) bv_stat(p,s,10,h/2,w-20,0,gfx);
    else if(w==BR_STRIP_W) bv_strip(p,s,0,h/2,w,gfx);
    else bv_performance(p,s,h>=BR_HUD_FULL_H);
#ifdef BR_MEASURE_API
    unsigned badge=br_measure_badge();
    if (badge) {
        int span=w-32, done=badge>30?span:1+(span-1)*(30-(int)badge)/30;
        bv_fill(p,16,h-5,span,3,BR_LINE);
        bv_fill(p,16,h-5,done,3,badge>30?BR_GREEN:BR_TEAL);
    }
#endif
}
static inline void bv_header(BrPaint *p,const BrStats *s,const char *title,int side,int paused) {
    const char *status=paused?"Rendering paused":"Game running";
    if(side) {
        bv_text(p,BR_INSET,28,242,23,title,BR_WHITE,BR_BG,0);
        bv_text(p,266,28,162,16,status,paused?BR_DIM:BR_GOLD,BR_BG,1);
        bv_box(p,16,54,412,54,12,BR_PANEL,BR_BG);
        bv_strip(p,s,16,81,412,0);
        return;
    }
    bv_fill(p,46,43,5,39,BR_TEAL);
    bv_text(p,66,61,820,36,title,BR_WHITE,BR_BG,0);
    bv_text(p,926,61,310,21,"NX2 BreRun  /  Direct",BR_TEAL,BR_BG,1);
    bv_fill(p,46,104,1190,1,BR_LINE);
    bv_box(p,46,BR_MENU_TOP,398,480,18,BR_PANEL,BR_BG);
    BrPaint card=*p;
    card.scale=(p->scale*398+BR_HUD_W/2)/BR_HUD_W;
    card.ox+=bv_px(p,46);
    card.oy+=bv_px(p,BR_MENU_TOP+6);
    bv_performance(&card,s,1);
    bv_text(p,46,676,398,21,status,paused?BR_DIM:BR_GOLD,BR_BG,0);
}
static inline void bv_row(BrPaint *p,int side,int pos,const char *label,const char *value,
                          int toggle,int chosen,int warning,int unavailable) {
    const int l=bv_left(side), span=bv_span(side), r=l+span-BR_INSET;
    const int y=BR_MENU_TOP+pos*BR_MENU_STEP, mid=y+BR_ROW_H/2, size=side?20:22;
    const uint32_t bg=chosen?BR_ACTIVE:BR_CARD;
    bv_box(p,l,y,span,BR_ROW_H,11,bg,BR_BG);
    if(chosen) bv_box(p,l+2,y+7,4,BR_ROW_H-14,2,BR_TEAL,bg);
    const int arrow=value && value[0]=='>' && !value[1];
    const int font=bv_px(p,size);
    int right=toggle>=0?100:arrow?14:value && *value?(p->measure(font,value)*1024+p->scale-1)/p->scale:0;
    if(right>span/2) right=span/2;
    const int start=l+BR_INSET, room=r-start-(right?right+12:0)-(warning?32:0);
    bv_text(p,start,mid,room,size,label,unavailable?BR_DIM:chosen?BR_TEAL:BR_WHITE,bg,0);
    if(warning) {
        const int tw=(p->measure(font,label)*1024+p->scale-1)/p->scale;
        const int cx=start+(tw>room?room:tw)+21;
        // Rasterize the two sloped edges at the target pixel density.
        const int center=p->ox+bv_px(p,cx), top=p->oy+bv_px(p,mid-10);
        const int height=bv_px(p,18);
        for(int i=0;i<height;i++) {
            const int width16=(2*i+1)*24/5, w=width16/16;
            uint32_t edge=bv_mix(bg,BR_GOLD,width16%16);
            p->fill(p->ctx,center-w,top+i,2*w+1,1,BR_GOLD);
            p->fill(p->ctx,center-w-1,top+i,1,1,edge);
            p->fill(p->ctx,center+w+1,top+i,1,1,edge);
        }
        bv_fill(p,cx-1,mid-4,3,6,BR_BG);bv_fill(p,cx-1,mid+4,3,2,BR_BG);
    }
    if (toggle>=0) {
        uint32_t base=toggle?BR_GREEN:BR_LINE;
        bv_text(p,r-100,mid,38,size,toggle?"On":"Off",toggle?BR_GREEN:BR_DIM,bg,1);
        bv_box(p,r-52,y+9,52,30,15,base,bg);
        bv_box(p,r-(toggle?26:48),y+13,22,22,11,toggle?BR_PANEL:BR_WHITE,base);
    } else if (arrow) {
        for(int i=0;i<9;i++) {
            bv_fill(p,r-11+i,y+15+i,3,2,BR_TEAL);
            bv_fill(p,r-11+i,y+31-i,3,2,BR_TEAL);
        }
    } else bv_text(p,r-right,mid,right,size,value,unavailable?BR_DIM:warning?BR_GOLD:BR_TEAL,bg,1);
}
static inline void bv_footer(BrPaint *p,int side,const char *hint,int warn) {
    static const char *const keys[]={"A","B","Y"}, *const labels[]={"Select","Back","Defaults"};
    const int left=bv_left(side), span=bv_span(side);
    bv_text(p,left,622,span,side?17:19,hint,warn?BR_GOLD:BR_DIM,BR_BG,0);
    bv_fill(p,left,644,span,1,BR_LINE);
    for(int i=0;i<3;i++) {
        const int ax=bv_key_x(side,i), w=bv_key_x(side,i+1)-BR_GAP-ax;
        const int tw=(p->measure(bv_px(p,17),labels[i])*1024+p->scale-1)/p->scale;
        const int k=ax+(w-36-tw)/2;
        bv_box(p,ax,BR_KEYS_Y,w,BR_ROW_H,11,BR_CARD,BR_BG);
        bv_box(p,k,BR_KEYS_Y+10,28,28,14,BR_WHITE,BR_CARD);
        bv_text(p,k,BR_KEYS_Y+24,28,17,keys[i],BR_BG,BR_WHITE,2);
        bv_text(p,k+36,BR_KEYS_Y+24,tw,17,labels[i],BR_WHITE,BR_CARD,0);
    }
}

#ifdef BR_MEASURE_API
static inline void bv_measure_decimal(BrMeasureText *t,uint64_t tenths) {
    br_mnum(t,tenths/10); br_mtext(t,"."); br_mnum(t,tenths%10);
}
static inline void bv_measure_cell(char *text,size_t cap,const BrMeasure *m,unsigned i) {
    BrMeasureText t={text,cap};
    if (m->frames) switch(i) {
    case 0: bv_measure_decimal(&t,m->fps10); return;
    case 1:
        if (m->p95>=BR_MEASURE_BINS-1) br_mtext(&t,">500 ms");
        else { br_mnum(&t,m->p95); br_mtext(&t," ms"); }
        return;
    case 2: case 3: {
        unsigned free_mib=i==2?m->ram:m->gpu;
        if (free_mib) { br_mnum(&t,free_mib-1); br_mtext(&t," MiB"); return; }
        break;
    }
    case 4:
        if (m->reads) {
            uint64_t us=m->us/m->reads;
            bv_measure_decimal(&t,us/100+(us%100>=50));
            br_mtext(&t," ms");
            return;
        }
        break;
    case 5:
        if (m->reads) { br_mnum(&t,m->pauses); return; }
        break;
    case 6:
        if (m->hits+m->misses) {
            br_mnum(&t,m->hits*100/(m->hits+m->misses)); br_mtext(&t,"%");
            return;
        }
        break;
    case 7:
        if (m->drain10) {
            br_mtext(&t,"~"); bv_measure_decimal(&t,m->drain10); br_mtext(&t,"%/h");
            return;
        }
        break;
    }
    br_mtext(&t,"--");
}
static inline void bv_measure_panel(BrPaint *p,int side,int classic) {
    BrMeasureView v={0};
    char tip[96],buf[32];
    if (br_measure_view(&v)) br_measure_tip(&v,classic,tip);
    else strcpy(tip,"Reading samples...");
    const int x=bv_left(side),span=bv_span(side),cell=(span-32)*3/10;
    const int top=BR_MENU_TOP+2*BR_MENU_STEP, left=x+16, width=span-32;
    bv_box(p,x,top,span,360,14,BR_PANEL,BR_BG);
    static const char *const labels[]={"Average FPS","P95 frame","Free RAM","Free graphics","Mean read","Reads >=50 ms","Shader hits","Battery use"};
    int fs=side?17:20;
    const char *label="30 s sample";
    if (v.left) label=bv_measure_status(buf,classic);
    else if (v.latest.frames) {
        BrMeasureText t={buf,sizeof buf};
        br_mtext(&t,"Done  ");
        if (v.latest.elapsed<1000) br_mtext(&t,"<1");
        else br_mnum(&t,v.latest.elapsed/1000);
        br_mtext(&t," s"); label=buf;
    }
    bv_text(p,left,top+23,width-2*cell,fs,label,BR_DIM,BR_PANEL,0);
    for (int j=0;j<2;++j) bv_text(p,left+width-(2-j)*cell,top+23,cell,fs,
        j?(v.left?"Current":"Latest"):"Previous",j?BR_TEAL:BR_DIM,BR_PANEL,1);
    bv_fill(p,left,top+43,width,1,BR_LINE);
    for (unsigned i=0;i<sizeof labels/sizeof labels[0];++i) {
        const int cy=top+63+32*i;
        bv_text(p,left,cy,width-2*cell,fs,labels[i],BR_DIM,BR_PANEL,0);
        for (int j=0;j<2;++j) {
            bv_measure_cell(buf,sizeof buf,j?&v.latest:&v.before,i);
            bv_text(p,left+width-(2-j)*cell,cy,cell,fs,buf,j?BR_WHITE:BR_DIM,BR_PANEL,1);
        }
    }
    bv_fill(p,left,top+308,width,1,BR_LINE);
    bv_text(p,left,top+332,width,fs,tip,BR_TEAL,BR_PANEL,0);
}
#endif
