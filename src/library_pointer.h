// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    int x,y,dx,dy,wheel;
    unsigned side,buttons;
    bool active;
} BrMouseSample;
typedef struct {
    int x,y,old_x,old_y;
    unsigned travel,side,buttons;
    uint64_t motion,activity,wheel_at;
    bool visible,absolute;
} BrMouse;
typedef struct { bool redraw,moved,click,back; int step; } BrPointerAction;

static inline int br_bound(int64_t v,int limit) {
    return v<0 ? 0 : v>=limit ? limit-1 : (int)v;
}

// Some firmware reports deltas without updating absolute coordinates. Require
// real motion, never just a shoulder-button press, before changing input modes.
static inline BrPointerAction br_pointer_read(BrMouse *p,BrMouseSample s,uint64_t now,int width,int height) {
    BrPointerAction a={0};
    if (!s.active || !s.side || p->side!=s.side || now<p->activity) {
        a.redraw=p->visible;
        *p=(BrMouse){.x=width/2,.y=height/2,.old_x=s.x,.old_y=s.y,.activity=now,
            .side=s.active ? s.side : 0,.buttons=s.buttons};
        return a;
    }
    unsigned pressed=s.buttons & ~p->buttons;
    p->buttons=s.buttons;
    if (p->old_x!=s.x || p->old_y!=s.y) p->absolute=true;
    p->old_x=s.x; p->old_y=s.y;
    int x=br_bound(p->absolute ? s.x : (int64_t)p->x+s.dx,width);
    int y=br_bound(p->absolute ? s.y : (int64_t)p->y+s.dy,height);
    int dx=x-p->x, dy=y-p->y;
    bool was=p->visible;
    if (now-p->motion>UINT64_C(250000000)) p->travel=0;
    if (dx || dy) {
        p->motion=now;
        if (p->travel<8) p->travel+=(unsigned)(dx<0?-dx:dx)+(unsigned)(dy<0?-dy:dy);
        p->x=x; p->y=y;
        if (p->travel>=8) p->visible=true;
        a.moved=p->visible;
    }
    if (p->visible && (a.moved || s.buttons || s.wheel)) p->activity=now;
    if (now-p->activity>UINT64_C(4000000000)) p->visible=false;
    a.redraw=was!=p->visible || a.moved;
    if (!p->visible || !was) return a;
    a.back=(pressed & 2)!=0;
    a.click=!a.back && (pressed & 1)!=0;
    if (!s.wheel) p->wheel_at=0;
    if (s.wheel && !s.buttons && now>=p->wheel_at) {
        a.step=s.wheel>0 ? -1 : 1;
        p->wheel_at=now+(p->wheel_at ? UINT64_C(135000000) : UINT64_C(350000000));
    }
    return a;
}

enum { BR_HIT_ROW, BR_HIT_ENTRY, BR_HIT_KEY, BR_HIT_LANGUAGE };
typedef struct { int x,y,w,h; unsigned type; uint64_t value; } BrHit;
typedef struct {
    BrHit items[64];
    unsigned count,dialog,page,global_row;
    const void *entries;
    size_t entry_count;
} BrHitMap;

static inline void br_bind(BrHitMap *m,int x,int y,int w,int h,unsigned type,uint64_t value) {
    if (m->count<sizeof m->items/sizeof *m->items && w>0 && h>0)
        m->items[m->count++]=(BrHit){x,y,w,h,type,value};
}

static inline const BrHit *br_target(const BrHitMap *m,int x,int y) {
    for (unsigned i=m->count;i>0;--i) {
        const BrHit *r=&m->items[i-1];
        if (x>=r->x && y>=r->y && x-r->x<r->w && y-r->y<r->h) return r;
    }
    return NULL;
}
