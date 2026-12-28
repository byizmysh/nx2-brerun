// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdio.h>
#include "library_display.h"
#include "cover.h"
enum {WIDTH=1920,HEIGHT=1080,BRAND_X=64,BRAND_Y=42,STRIDE=2592};
#include "frame_copy.h"
static uint32_t src[1080][1920],dst[1442][STRIDE];
static unsigned ref(unsigned a,unsigned b) {return (3*a+b+2)/4;}
typedef int Result;
typedef uint64_t u64;
typedef int32_t s32;
typedef struct {int active;} Framebuffer;
#include <stdatomic.h>
#define R_FAILED(x) ((x)!=0)
#define R_SUCCEEDED(x) ((x)==0)
#define PIXEL_FORMAT_RGBA_8888 1
#define nwindowGetDefault() 1
#define AppletOperationMode_Console 1
static unsigned br_tv_ui, test_mode=1;
#define appletGetOperationMode() test_mode
#define appletGetDefaultDisplayResolution(w,h) (*(w)=3840,*(h)=2160,0)
#define InfoType_TotalMemorySize 160
#define InfoType_UsedMemorySize 64
#define svcGetInfo(out,type,p,i) (*(out)=(type)*1024*1024,0)
static int active,failed,linear;
static Result framebufferCreate(Framebuffer *fb,int win,int w,int h,int fmt,int n) {
    assert(!active && !fb->active && win && fmt && n==2 && w*9==h*16);
    if (failed && w>=failed) return 1;
    active=w;
    fb->active=w;
    return 0;
}
static void framebufferClose(Framebuffer *fb) {assert(fb->active==active && active);active=0;}
static Result framebufferMakeLinear(Framebuffer *fb) { return linear && fb->active>=linear; }
#include "display_mode.inc"
int main(void) {
    assert(!atomic_load(&display_changed) && requested_width()==2560 && br_tv_ui);
    test_mode=0; assert(requested_width()==1920 && !br_tv_ui);
    assert(br_display_target(false,3840,2160,1ull<<30,0)==1920);
    assert(br_display_target(true,1920,1080,1ull<<30,0)==1920);
    assert(br_display_target(true,2560,1440,1ull<<30,2ull<<30)==1920);
    assert(br_display_target(true,2560,1440,95ull<<20,0)==1920);
    Framebuffer fb;
    uint16_t map[WIDTH];
    for (int i=0;i<4;++i) {
        int w=2560,h=0;
        failed=i==1?2560:0;linear=i==2?1920:i==3?1280:0;
        Result rc=open_surface(&fb,&w,&h,map);
        assert((rc!=0)==(i==3));
        assert((w==active && w==(int[]){2560,1920,1280,0}[i]));
        if (w==1280) assert(map[1279]==1918);
        if (!rc) framebufferClose(&fb);
    }
    uint32_t r=11;
    for (int y=0;y<1080;y++) for (int x=0;x<1920;x++) src[y][x]=(r=r*1664525u+1013904223u);
    memset(dst,0x77,sizeof dst);
    copy_frame((unsigned char*)dst[1],sizeof dst[0],2560,1440,&src[0][0],NULL,NULL);
    for (int y=0;y<1442;++y) for(int x=0;x<STRIDE;++x) {
        if (!y || y==1441 || x>=2560) {assert(dst[y][x]==0x77777777);continue;}
        int j=y-1;
        int yy=j/4*3+(j%4>0)+(j%4==3),xx=x/4*3+(x%4>0)+(x%4==3);
        int y2=j/4*3+(j%4>=2)*2,x2=x/4*3+(x%4>=2)*2;
        for (unsigned shift=0;shift<32;shift+=8) {
#define CH(v,u) ((src[v][u]>>shift)&255u)
            assert(((dst[y][x]>>shift)&255u)==ref(ref(CH(yy,xx),CH(yy,x2)),ref(CH(y2,xx),CH(y2,x2))));
        }
    }
    puts("PASS docked display, fallback, all 1440p pixels, stride and guard rows");
}
