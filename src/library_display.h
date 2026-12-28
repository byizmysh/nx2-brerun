// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

// The layout, touch coordinates and menu caches stay in logical Full HD.
// Do not spend a 4K surface on the library. Leave space for scan/cover workers.
static inline int br_display_target(bool docked,int w,int h,uint64_t total,uint64_t used) {
    if (docked && w>=2560 && h>=1440 && w<=16384 && h<=16384 &&
        total>=used && total-used>=UINT64_C(96)*1024*1024) return 2560;
    return 1920;
}

// Retry smaller surfaces even when creation succeeded but the linear shadow
// could not be allocated. A failed probe must not leave a registered window.
static inline int br_next_surface(int width) {
    return width==2560?1920:width==1920?1280:0;
}

// Interpolate four channels at once, in two independent pairs. A slightly
// steeper filter keeps thin strokes clear without sharpening halos.
static inline uint32_t br_tv_quarter(uint32_t a,uint32_t b) {
    const uint32_t mask=0x00ff00ffu,round=0x00020002u;
    return ((((a&mask)*3+(b&mask)+round)>>2)&mask) |
        (((((a>>8)&mask)*3+((b>>8)&mask)+round)<<6)&~mask);
}

static inline void br_tv_row(uint32_t *dst,const uint32_t *src) {
    for (int i=0;i<1920;i+=3,dst+=4) {
        dst[0]=src[i];
        dst[1]=br_tv_quarter(src[i+1],src[i]);
        dst[2]=br_tv_quarter(src[i+1],src[i+2]);
        dst[3]=src[i+2];
    }
}

// Keep reads on normal RAM. The display surface may be write-combined.
static inline void br_copy_tv(unsigned char *out,size_t stride,const uint32_t *src) {
    uint32_t top[2560],mid[2560],bottom[2560];
    for (int y=0;y<1080;y+=3,src+=3*1920,out+=4*stride) {
        br_tv_row(top,src);
        br_tv_row(mid,src+1920);
        br_tv_row(bottom,src+3840);
        memcpy(out,top,sizeof top);
        uint32_t *a=(uint32_t *)(out+stride), *b=(uint32_t *)(out+2*stride);
        for (int j=0;j<2560;++j) {
            a[j]=br_tv_quarter(mid[j],top[j]);
            b[j]=br_tv_quarter(mid[j],bottom[j]);
        }
        memcpy(out+3*stride,bottom,sizeof bottom);
    }
}
