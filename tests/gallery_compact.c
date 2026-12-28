// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "cover.h"
enum { WIDTH=1920, HEIGHT=1080, BRAND_X=64, BRAND_Y=42, STRIDE=1296 };
#include "frame_copy.h"

static uint32_t src[HEIGHT][WIDTH], out[722][STRIDE];
static uint32_t icon[47][47];
int main(void) {
    uint32_t random=1234;
    for (int y=0;y<HEIGHT;y++) for (int x=0;x<WIDTH;x++) {
        random=random*1664525u+1013904223u;
        src[y][x]=random|0xff000000u;
    }
    memset(out,0x5c,sizeof out);
    copy_gallery_compact((unsigned char *)out[1],sizeof out[0],&src[0][0],NULL);
    // Independent reference: integrate nine half-pixel samples per output pixel.
    for (int y=0;y<720;y++) for (int x=0;x<1280;x++) {
        uint32_t expected=0xff000000u;
        for (unsigned shift=0;shift<24;shift+=8) {
            unsigned sum=0;
            for (int j=0;j<3;j++) for (int i=0;i<3;i++)
                sum+=(src[(3*y+j)/2][(3*x+i)/2]>>shift)&255u;
            expected|=((sum+4)/9)<<shift;
        }
        assert(out[y+1][x]==expected);
    }
    const uint32_t adjacent=out[29][42];
    memset(icon,0xff,sizeof icon);
    const Cover brand={.pixels=(unsigned char *)icon,.width=47,.height=47};
    copy_gallery_compact((unsigned char *)out[1],sizeof out[0],&src[0][0],&brand);
    assert(out[29][42]==adjacent && out[29][43]==UINT32_MAX && out[75][89]==UINT32_MAX);
    for (int y=0;y<722;y++) for (int x=0;x<STRIDE;x++)
        if (y==0 || y==721 || x>=1280) assert(out[y][x]==0x5c5c5c5cu);
    copy_frame((unsigned char *)out[1],sizeof out[0],1280,720,&src[0][0],
               (uint16_t[1280]){0},NULL);
    assert(out[1][0]==src[0][0]);
    puts("Gallery 720p: all 921600 pixels, logo, stride and guards passed");
}
