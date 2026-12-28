// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdbool.h>
#include <stdint.h>

// Coordinates are in the same 1920 x 1080 space as the library hit map.
typedef struct {
    bool armed,active,drag;
    uint32_t finger;
    uint64_t start;
    int x,y,dx,dy;
} BrGesture;

typedef enum { BR_TOUCH_NONE, BR_TOUCH_START, BR_TOUCH_TAP, BR_TOUCH_PREV, BR_TOUCH_NEXT } BrTouchAction;

static inline BrTouchAction br_touch_read(BrGesture *g,bool enabled,int count,uint32_t finger,
                                          int x,int y,uint64_t now) {
    // Require a hands-off sample before accepting a new gesture, including
    // after a dialog, a focus change or a second finger touching the screen.
    if(!enabled || count<0 || count>1 ||
       (count && (x<0 || y<0 || x>=1920 || y>=1080)) ||
       (g->active && ((count && finger!=g->finger) || now<g->start ||
                      now-g->start>UINT64_C(900000000)))) {
        *g=(BrGesture){0};
        return BR_TOUCH_NONE;
    }
    if(!count) {
        g->armed=true;
        if(!g->active) return BR_TOUCH_NONE;
        g->active=false;
        if(!g->drag) return BR_TOUCH_TAP;
        int ax=g->dx<0?-g->dx:g->dx,ay=g->dy<0?-g->dy:g->dy;
        if(ax>=108 && 2*ax>=3*ay) return g->dx<0?BR_TOUCH_NEXT:BR_TOUCH_PREV;
        if(ay>=90 && 2*ay>=3*ax) return g->dy<0?BR_TOUCH_NEXT:BR_TOUCH_PREV;
        return BR_TOUCH_NONE;
    }
    if(!g->active) {
        if(!g->armed) return BR_TOUCH_NONE;
        *g=(BrGesture){.active=true,.finger=finger,.start=now,.x=x,.y=y};
        return BR_TOUCH_START;
    }
    g->dx=x-g->x;
    g->dy=y-g->y;
    if(g->dx*g->dx+g->dy*g->dy>26*26) g->drag=true;
    return BR_TOUCH_NONE;
}
