// SPDX-License-Identifier: MIT
// Shared display proportions. Units describe a fraction of the visible
// picture. The backing texture can be smaller than the destination.
#pragma once
#include <stdint.h>
enum { BR_REF_W=1280, BR_REF_H=720, BR_SIDE_W=444, BR_FPS_W=124, BR_FPS_H=56,
       BR_STRIP_W=448, BR_STRIP_H=54, BR_HUD_W=300, BR_HUD_GRAPH_H=256, BR_HUD_FULL_H=352, BR_HUD_H=BR_HUD_FULL_H };
static inline int br_fraction(int n,int dest,int base) { return (n*dest+base/2)/base; }

// A rectangular texture copy ignores the source alpha. Skip the pixels
// outside the silhouette entirely, even for Solid and the first frame.
static inline int br_inset(int row,int height,int radius) {
    int y=row<height-1-row?row:height-1-row;
    if (y>=radius) return 0;
    int dy=2*(radius-y)-1,x=0;
    while (x<radius && (2*(radius-x)-1)*(2*(radius-x)-1)+dy*dy>4*radius*radius) ++x;
    return x;
}
static inline int br_band(int row,int height,int radius,int *cut) {
    *cut=br_inset(row,height,radius);
    return !*cut && row<height/2 ? height-2*row : 1;
}

static inline uint32_t br_glass_pixel(uint32_t ink,uint32_t scene,unsigned alpha,int ten) {
    const unsigned step=ten?10:8,mask=(1u<<step)-1;
    uint32_t result=ten?0xc0000000u:0xff000000u;
    for (unsigned shift=0;shift<step*3;shift+=step)
        result|=((((ink>>shift)&mask)*alpha+((scene>>shift)&mask)*(100-alpha)+50)/100)<<shift;
    return result;
}
