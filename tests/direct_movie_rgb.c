// SPDX-License-Identifier: GPL-2.0-only
// Freestanding so the target NEON path can also run under AArch64 emulation.
#include "switch1/direct_movie_rgb.h"
static uint8_t y[1937*1080],u[969*540],v[973*540];
static uint32_t out[1920*1080+1];
static unsigned seed=121;
static uint8_t sample(void) {
    seed=1664525u*seed+1013904223u;
    return seed>>24;
}
static unsigned channel(int n) { return n<=0 ? 0u : n>=255*256 ? 255u : (unsigned)n/256; }
int main(void) {
    const BrVP9Picture f={{y,u,v},{1937,969,973}};
    for (unsigned j=0;j<sizeof y;j++) y[j]=sample();
    for (unsigned j=0;j<sizeof u;j++) u[j]=sample();
    for (unsigned j=0;j<sizeof v;j++) v[j]=sample();
    const unsigned wh[][2]={{2,2},{14,6},{16,4},{18,8},{854,480},{1280,720},{1918,1078},{1920,1080}};
    for (unsigned k=0;k<sizeof wh/sizeof *wh;k++) for (unsigned order=0;order<2;order++) {
        unsigned w=wh[k][0],h=wh[k][1];
        out[w*h]=0x12345678;
        br_pack_planar(out,&f,w,h,order);
        if (out[w*h]!=0x12345678) return 1;
        for (unsigned j=0;j<h;j++) for (unsigned i=0;i<w;i++) {
            int l=298*(y[j*1937+i]-16)+128, a=u[j/2*969+i/2]-128,c=v[j/2*973+i/2]-128;
            unsigned r=channel(l+(h>=720?459:409)*c), b=channel(l+(h>=720?541:516)*a);
            unsigned g=channel(l+(h>=720?-55:-100)*a+(h>=720?-136:-208)*c);
            uint32_t expected=0xff000000u|(order?b:r)|(g<<8)|((order?r:b)<<16);
            if (out[j*w+i]!=expected) return 2;
        }
    }
    return 0;
}
