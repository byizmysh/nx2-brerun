#include "cover.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { WIDTH=1920, HEIGHT=800 };
static uint32_t pixels[WIDTH*HEIGHT];
static int clip_top, clip_bottom;
static const int pixel_width = WIDTH;
#include "cover_pixels.inc"

static uint32_t expected(uint32_t bg, const unsigned char *p) {
    if (!p[3]) return bg;
    uint32_t color = 0xff000000;
    for (unsigned c=0; c<3; ++c) {
        unsigned back = (bg >> (c*8)) & 255;
        color |= ((p[c]*p[3] + back*(255-p[3]))/255) << (c*8);
    }
    return color;
}

static void check(const Cover *src, int w, int h, int y) {
    const int left = w == WIDTH ? 0 : 7;
    const uint32_t bg=0xff765432;
    for (size_t i=0; i<WIDTH*HEIGHT; ++i) pixels[i]=bg;
    cover_pixels(left,y,w,h,src);
    for (int j=0; j<HEIGHT; ++j) for (int i=0; i<WIDTH; ++i) {
        uint32_t value=bg;
        if (j>=y && j<y+h && j>=clip_top && j<clip_bottom && i>=left && i<left+w) {
            size_t pos=(size_t)((j-y)*src->height/h)*src->width+(i-left)*src->width/w;
            value=expected(bg,src->pixels+4*pos);
        }
        assert(pixels[j*WIDTH+i]==value);
    }
}

int main(int argc, char **argv) {
    (void)argv;
    Cover src={.width=257,.height=249};
    src.pixels=malloc(4u*src.width*src.height);
    assert(src.pixels);
    for (int i=0; i<src.width*src.height; ++i) {
        unsigned char *p=src.pixels+4*i;
        p[0]=(unsigned char)(i*41);p[1]=(unsigned char)(i*83);p[2]=(unsigned char)(i*127);
        p[3]=(unsigned char)(i%7==0 ? 0 : i%5==0 ? 128 : 255);
    }
    clip_top=38;clip_bottom=755;
    if (argc>1) {
        clock_t begin=clock();
        for (int i=0; i<200; ++i) {
            int y=50+(i&15);
            for(int k=0;k<6;++k) cover_pixels(10+260*k,y,242,242,&src);
            cover_pixels(0,320,548,350,&src);
        }
        printf("%.3f ms, check %08x\n",(double)(clock()-begin)*1000/CLOCKS_PER_SEC,pixels[75*WIDTH+80]);
    } else {
        check(&src,242,242,-19);check(&src,548,299,704);check(&src,1,1,38);
        check(&src,WIDTH,150,80);check(&src,70,100,-102);check(&src,251,239,130);
        puts("Matched every RGBA pixel across clipping, alpha, enlargement and reduction.");
    }
    free(src.pixels);
    return 0;
}
