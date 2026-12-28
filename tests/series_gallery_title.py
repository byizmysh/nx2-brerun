"""Check the real title timing and redraw bounds without console services."""
from pathlib import Path
import subprocess, tempfile

src=Path(__file__).resolve().parents[1]/'src'
case=r'''
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
enum { WIDTH=1920,HEIGHT=1080, TEXT=1,PANEL=2 };
static uint32_t pixels[WIDTH*HEIGHT];
static int pixel_width=WIDTH,clip_top=0,clip_bottom=HEIGHT;
static int text_width(const char *s,int scale){(void)scale;return strlen(s)*24;}
static void text(int x,int y,const char*s,int ink,int bg,int scale,int width){(void)x;(void)y;(void)s;(void)ink;(void)bg;(void)scale;(void)width;}
static unsigned next_utf8(const char **s){return (unsigned char)*(*s)++;}
static const unsigned char* font_find(unsigned c,int scale){
    (void)c;(void)scale;static const unsigned char g[13]={[8]=255,[10]=23,[12]=24};return g;
}
static void glyph_clipped(int x,int y,const unsigned char *g,int ink,int scale,int left,int right){
    (void)g;(void)ink;(void)scale;
    for(int i=x-1;i<x+22;i++) if(i>=left&&i<right)pixels[WIDTH*y+i]=1;
}
static uint32_t gallery_mix(uint32_t a,uint32_t b,unsigned q){return q>128?b:a;}
#include "library_marquee.inc"
int main(void){
    BrMarquee *m=&title_scroll;
    library_title(96,826,780,2,"Short");
    assert(!m->distance&&!title_tick(m,1));
    const char *long_name="A very long title with extra text and more text";
    library_title(96,826,780,2,long_name);
    assert(m->distance>0&&!title_tick(m,1000000000));
    assert(title_tick(m,2200000001ULL)&&m->offset==72);
    redraw_title();
    library_title(96,826,780,2,long_name);
    assert(m->offset==72);
    int d=m->distance;
    uint64_t half=1200+(d*1000+71)/72;
    assert(title_offset(d,half*1000000)==d);
    assert(title_offset(d,(half+1000)*1000000)==d);
    assert(title_offset(d,(half+2200)*1000000)==d-72);
    assert(!title_offset(d,2*half*1000000));
    for(int y=0;y<HEIGHT;y++)for(int x=0;x<WIDTH;x++)
        if(x<96||x>=876||y<810||y>=892)assert(!pixels[y*WIDTH+x]);
    library_title(96,826,780,2,"A different title, also longer than the field");
    assert(!m->offset);
    library_title(96,826,780,2,"New");
    assert(!m->distance&&!title_tick(m,UINT64_MAX));
}
'''
with tempfile.TemporaryDirectory() as td:
    out=Path(td)/'run'
    subprocess.run(['cc','-std=c17','-fsanitize=address,undefined','-no-pie','-Wall','-Werror',
                    '-I',src,'-x','c','-','-o',out],input=case,text=True,check=True)
    subprocess.run([out],check=True)
print('PASS title hold, reverse, redraw, clipping and reset')
