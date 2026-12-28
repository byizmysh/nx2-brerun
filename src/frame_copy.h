#pragma once
#include "library_display.h"

static inline void copy_compact_brand(unsigned char *output,size_t stride,int width,int height,const Cover *brand) {
    if (width != WIDTH && brand && brand->pixels) {
        const int x = (BRAND_X * width + WIDTH - 1) / WIDTH;
        const int y = (BRAND_Y * height + HEIGHT - 1) / HEIGHT;
        const size_t row_bytes = (size_t)brand->width * 4;
        for (int row = 0; row < brand->height; ++row)
            memcpy(output + (size_t)(y + row) * stride + x * 4,
                   brand->pixels + (size_t)row * row_bytes, row_bytes);
    }
}

// A 3x3 group maps exactly onto 2x2 pixels. The outside tap covers
// two thirds of each axis, the center tap one third. All input is opaque.
static inline uint32_t br_area_pixel(uint32_t a,uint32_t b,uint32_t c,uint32_t d) {
    uint32_t out=0xff000000u;
    for (unsigned shift=0;shift<24;shift+=8) {
        unsigned sum=4*((a>>shift)&255u)+2*(((b>>shift)&255u)+((c>>shift)&255u))+((d>>shift)&255u);
        out|=((sum+4)/9)<<shift;
    }
    return out;
}

// Called only for the 1920x1080 -> 1280x720 Gallery fallback. No temporary
// frame or extra allocation. Retain the native compact logo after filtering.
static inline void copy_gallery_compact(unsigned char *output,size_t stride,const uint32_t *scene,const Cover *brand) {
    for (int y=0;y+2<HEIGHT;y+=3) {
        uint32_t *top=(uint32_t *)(output+(size_t)(y/3*2)*stride);
        uint32_t *bottom=(uint32_t *)((unsigned char *)top+stride);
        const uint32_t *a=scene+y*WIDTH,*b=a+WIDTH,*c=b+WIDTH;
        for (int x=0,k=0;x+2<WIDTH;x+=3,k+=2) {
            top[k]=br_area_pixel(a[x],a[x+1],b[x],b[x+1]);
            top[k+1]=br_area_pixel(a[x+2],a[x+1],b[x+2],b[x+1]);
            bottom[k]=br_area_pixel(c[x],c[x+1],b[x],b[x+1]);
            bottom[k+1]=br_area_pixel(c[x+2],c[x+1],b[x+2],b[x+1]);
        }
    }
    copy_compact_brand(output,stride,WIDTH*2/3,HEIGHT*2/3,brand);
}

// Copy a finished Full HD scene into a padded or scaled output buffer.
static void copy_frame(unsigned char *output, size_t stride, int width, int height, const uint32_t *scene,
                       const uint16_t *screen_x, const Cover *brand) {
    if (WIDTH==1920 && HEIGHT==1080 && width==2560 && height==1440) {
        br_copy_tv(output,stride,scene);
        return;
    }
    for (int y = 0; y < height; ++y) {
        uint32_t *line = (uint32_t *)(output + (size_t)y * stride);
        const uint32_t *input = scene + (y * HEIGHT / height) * WIDTH;
        if (width == WIDTH) memcpy(line, input, WIDTH * sizeof(*line));
        else for (int x = 0; x < width; ++x) line[x] = input[screen_x[x]];
    }
    copy_compact_brand(output,stride,width,height,brand);
}
