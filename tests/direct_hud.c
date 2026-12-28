#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "direct_hud.h"
#include "direct_ips.h"
#include "direct_panel_status.h"
typedef uint8_t u8;
typedef uint64_t u64;
#define InfoType_UsedMemorySize 1
#define CUR_PROCESS_HANDLE 2
#define nx2_log(...) ((void)0)
static u64 ticks,slept;
static void svcSleepThread(int64_t ns){assert(ns>0 && ns<=33333334);slept+=ns;}
static u64 armGetSystemTick(void){ return ticks; }
static u64 armTicksToNs(u64 t){ return t; }
static int svcGetInfo(u64 *out, int type, int handle, int id) {
    assert(handle==2 && !id);
    if(type==31 || type==32){ *out=(uint64_t)(type==31?128:35)<<20;return 0;}
    assert(type==1);
    *out=UINT64_C(6000)<<20;
    return 0;
}
static int queried;
static int query_count(void *builder) { assert(builder==(void*)9);return queried; }
static void *query_texture(void *builder,int i) { assert(builder==(void*)9 && i>=0 && i<queried); return (void*)(uintptr_t)(i+5); }
static void *real_get(void *d, const char *name) {
    if (d==(void*)2 && !strcmp(name,"nvnWindowBuilderGetNumTextures")) return query_count;
    if (d==(void*)2 && !strcmp(name,"nvnWindowBuilderGetTexture")) return query_texture;
    return NULL;
}
static void cropped(void *window,int *v) {
    assert(window==(void*)3);
    v[0]=6; v[1]=12; v[2]=1280; v[3]=720;
}
static _Alignas(4096) u8 memory[BR_SCREEN_POOL];
static _Alignas(4096) u8 background[BR_BLEND_POOL+BR_BLEND_PAGE];
static void *iz_hud_storage=memory,*iz_hud_blend=background;
static unsigned cache_calls,readbacks;
static void armDCacheFlush(void *ptr,size_t bytes) {
    assert((u8 *)ptr>=background && (u8 *)ptr+bytes<=background+BR_BLEND_POOL);
    cache_calls++;
}
static unsigned iz_game_hud_mode=4;
static bool iz_hud_menu=true,iz_hud_sidebar,iz_hud_visible=true;
static unsigned iz_hud_keys, iz_hud_initial_cap, iz_hud_dynamic, iz_hud_target, iz_hud_display_mode;
static unsigned iz_hud_display_w, iz_hud_display_h;
static uint64_t test_buttons;
static void test_one(void *dst,const uint32_t *id) {
    (void)id;memcpy((uint8_t*)dst+8,&test_buttons,8);
}
static int test_many(void *dst,int n,const uint32_t *id) {
    for (int i=0;i<n;++i) test_one((uint8_t*)dst+i*40,id);
    return n;
}
static uint32_t finger,tx,ty;
static void test_touch(void *dst) {
    memcpy((uint8_t*)dst+8,&finger,4);memcpy((uint8_t*)dst+32,&tx,4);memcpy((uint8_t*)dst+36,&ty,4);
}
static unsigned touch_init_calls,real_message;
static int test_mode(void) {return 1;}
static uint8_t test_pop(uint32_t *m){ if(real_message){*m=real_message; real_message=0;return 1;}return 0; }
static void test_init(void) {++touch_init_calls;}
static void *nx2_symbol(const char *name) {
    if(strstr(name,"OperationMode") || strstr(name,"PerformanceMode")) return test_mode;
    if(strstr(name,"TryPopNotification"))return test_pop;
    if(strstr(name,"InitializeTouchScreen"))return test_init;
    if(strstr(name,"TouchScreen"))return test_touch;
    return strstr(name,"States")?(void*)test_many:(void*)test_one;
}
static int patch_count, requested=-1;
int iz_ips_count(void) {return patch_count;}
unsigned iz_ips_revision(void) {return 1;}
bool iz_ips_request(int i) {requested=i; return true;}
bool iz_ips_on(int i) {return i==1;}
bool iz_ips_applied(int i) {return i==2;}
IzIpsResult iz_ips_result(int i) {return i==2?IZ_IPS_APPLIED:IZ_IPS_OFF;}
bool iz_ips_busy(int i) {return i==3;}
bool iz_ips_failed(int i) {return i==4;}
const char *iz_ips_name(int i) {assert(i>=0 && i<patch_count);return "Detail";}
static unsigned remembered;
void iz_overlay_request(unsigned mode,int sidebar) { remembered=mode*2+sidebar; }
#include "direct_trace.h"
#define BR_HUD_SENSOR_TEST
static uint64_t sample_sensors=(UINT64_C(63)<<32)|(2<<16)|(36<<8)|84;
uint64_t br_sensor_get(void) { return sample_sensors; }
#include "direct_hud.inc"
static unsigned busy, submitted, released, fenced, copies, retired_views;
static void *blocked_fence;
static void retire_view(void *v) { assert(v); ++retired_views; }
static int format=0x9a;
static bool testing_menu;
static int getformat(void *t) { assert(t==(void *)5); return format; }
static int width(void *t) { assert(t); return 1920; }
static int height(void *t) { assert(t); return 1080; }
static void begin(void *c) {assert(c);}
static u64 end(void *c){assert(c);return submitted+100;}
static void command(void *c,void *pool,intptr_t off,size_t size) {
    assert(c && pool && off>=65536 && (size_t)off+size<=sizeof memory);
}
static void control(void *c,void *ctrl,size_t size){assert(c && ctrl && size>=1024);}
static void copy(void *c,u64 addr,void *t,void *v,const int *rect,int flags) {
    assert(c && addr>=1 && addr-1+65536<=sizeof memory && t==(void*)5 && !v && !flags);
    if (testing_menu) {
        assert(rect[0]>=0 && rect[1]>=0 && rect[3]>0 && rect[4]>0);
        assert(rect[0]+rect[3]<=1920 && rect[1]+rect[4]<=1080);
        assert(addr-1+rect[3]*rect[4]*4<=sizeof memory);
        ++copies;return;
    }
    int x0=hud.crop?22:16,y0=hud.crop?12+720-BR_HUD_H-16:1080-BR_HUD_H-16;
    int row=rect[1]-y0,cut=br_inset(row,BR_HUD_H,14);
    assert(rect[0]==x0+cut && rect[3]==BR_HUD_W-2*cut && rect[5]==1);
    assert(row>=0 && row+rect[4]<=BR_HUD_H && rect[4]>0);
    if (!row) assert(cut>0);
    ++copies;
}
static void submit(void *q,int n,const u64 *handle){assert(q && n==1 && *handle==submitted+100);++submitted;}
static unsigned wait_frame(void *s,u64 ns){ assert(s && !ns); return s==blocked_fence?3:busy?2:0; }
static void release(void *d,u64 h){ assert(d && h>=100);++released; }
static unsigned flushes;
static void flush(void *q){assert(q && fenced==flushes+1);++flushes;}
static void fence(void *q,void *s,int a,int b){assert(q && s && !a && !b); ++fenced;}
static void save_view(const char *file,BrPanel p) {
    FILE *f=fopen(file,"wb"); assert(f);
    fprintf(f,"P6\n%u %u\n255\n",p.width,p.height);
    for (unsigned i=0;i<p.width*p.height;++i) fwrite(p.pixels+i,1,3,f);
    assert(!fclose(f));
}
#include "measure.inc"
static void preview(void) {
    BrMeter m={.fps=60,.frame_ms=17,.memory_mib=5972,.graphics_mib=35,.graphics_limit=128,.valid=true};
    for (unsigned i=0;i<60;i++) m.history[i]=58+i%5-((i>=23 && i<27)?40:i>48?17:0);
    BrPanel full={(uint32_t*)memory,1280,720,false,false,false,0};
    BrMenu menu={.open=true,.can_blend=true,.can_mode=true,.opacity=75,.mode=4,.row=0};
    iz_hud_display_w=1920; iz_hud_display_h=1080;
    br_timeline.metrics=(3u<<16)|21;
    br_screen(full,&menu,&m,2560,1440);
    save_view("overlay-switch2.ppm",full);
    menu.sidebar=true;full.width=444;
    iz_hud_display_w=1920; iz_hud_display_h=1080;
    br_screen(full,&menu,&m,2560,1440);
    save_view("sidebar-switch2.ppm",full);
    full.width=666;full.height=1080;
    menu.page=BR_GRAPHICS_PAGE;menu.row=BR_CAP;menu.cap=2;
    br_screen(full,&menu,&m,1920,1080);
    save_view("graphics-switch2.ppm",full);
    menu.page=BR_VIEW_PAGE;menu.row=BR_MODE_ROW;
    br_screen(full,&menu,&m,1920,1080);
    save_view("settings-switch2.ppm",full);
    menu.page=BR_TEST_PAGE;menu.row=BR_START_TEST;
    br_bench.view.before=(BrMeasure){.frames=1210,.fps10=403,.p95=31,.ram=184,.gpu=14,.drain10=226,.reads=160,.us=680000,.hits=23,.misses=5};
    br_bench.view.latest=(BrMeasure){.frames=840,.fps10=280,.p95=49,.ram=167,.gpu=4,.drain10=249,.reads=172,.us=890000,.hits=25,.misses=2};
    br_screen(full,&menu,&m,1920,1080);
    save_view("measure-switch2.ppm",full);
    BrPanel small={full.pixels,BR_HUD_W,BR_HUD_FULL_H,false,false,false,0};
    br_render_panel(small,&m,2560,1440,false);save_view("hud-switch2.ppm",small);
    const int sizes[][2]={{BR_FPS_W,BR_FPS_H},{BR_STRIP_W,BR_STRIP_H},{BR_HUD_W,BR_HUD_GRAPH_H},{BR_HUD_W,BR_HUD_FULL_H}};
    const char *names[]={"fps","compact","graphs","full"};
    for(int classic=0;classic<2;classic++) {
        BrStats s=br_stats(&m,2560,1440);
        s.classic=classic;
        s.cpu=44;s.gpu=89;s.mode="Handheld";
        for(int i=0;i<60;i++){s.cpu_line[i]=40+i%11;s.gpu_line[i]=81+i%16;}
        sample_sensors=(UINT64_C(63)<<32)|(2<<16)|(36<<8)|84;
        for(int i=0;i<6;i++) {
            const int mode=i>3?3:i;
            BrPanel panel={full.pixels,sizes[mode][0],sizes[mode][1],false,false,false,0};
            if(i==4){
                s.timing=0;s.fps=s.ms=s.limit=s.memory=s.system_w=s.system_h=0;s.cpu=s.gpu=-1;
                sample_sensors=0;
            }
            if(i==5){
                s.timing=(65535u<<16)|256;s.fps=120;s.ms=1000;s.limit=1024;s.used=1023;s.memory=11264;
                s.cpu=s.gpu=100;s.system_w=3840;s.system_h=2160;s.mode="Docked (charging)";
                sample_sensors=(UINT64_C(10000)<<32)|(1<<16)|(101<<8)|16;
            }
            BrPaint paint={&panel,1024,0,0,br_span,br_caption,br_text_width};
            bv_panel(&paint,&s,panel.width,panel.height,0);
            char name[64];
            snprintf(name,sizeof name,"%s-%d.ppm",i==4?"missing":i==5?"peak":names[i],classic?1:2);
            save_view(name,panel);
        }
    }
}
static void test_controls(void) {
    const unsigned initial_submissions=submitted;
    const char *one="_ZN2nn3hid12GetNpadStateEPNS0_16NpadFullKeyStateERKj";
    const char *many="_ZN2nn3hid13GetNpadStatesEPNS0_16NpadFullKeyStateEiRKj";
    assert(!br_hud_controller("unrelated"));
    iz_hud_menu=false;assert(!br_hud_controller(one));
    iz_hud_dynamic=1;iz_hud_target=2;iz_hud_display_mode=1;
    assert(!br_hud_controller(one));
    int (*read_mode)(void)=br_hud_controller("_ZN2nn2oe16GetOperationModeEv");
    assert(br_menu_frame(ticks,true,1280,720,true).cap==1);
    assert(read_mode && read_mode()==1 && iz_hud_display_mode==2);
    assert(br_menu_frame(ticks,true,1920,1080,true).cap==1);
    iz_hud_target=4;
    assert(br_menu_frame(ticks,true,1920,1080,true).cap==3);
    br_keys.state.cap=2;
    assert(read_mode()==1 && br_menu_frame(ticks,true,1920,1080,true).cap==2);
    iz_hud_display_mode=1;
    assert(br_menu_frame(ticks,true,1280,720,true).cap==2);
    iz_hud_target=2;
    assert(br_menu_frame(ticks,true,1280,720,true).cap==1);
    br_keys.state.cap=iz_hud_dynamic=iz_hud_target=0;
    iz_hud_menu=true;
    BrManyPads batch=br_hud_controller(many);
    BrOnePad sample=br_hud_controller(one);
    assert(sample && batch);
    uint64_t buf[5*17]={0};
    unsigned id=0;
    test_buttons=BR_A;sample(buf,&id);assert(buf[1]==BR_A);
    iz_hud_keys=BR_KEYS_TRIGGERS;
    test_buttons=BR_PLUS_MINUS;sample(buf,&id);
    assert(!br_keys.state.open && buf[1]==BR_PLUS_MINUS);
    test_buttons=BR_KEYS_Z;sample(buf,&id);assert(br_keys.state.open && !buf[1]);
    test_buttons=0;sample(buf,&id);test_buttons=BR_B;sample(buf,&id);assert(!br_keys.state.open);
    test_buttons=0;sample(buf,&id);
    iz_hud_keys=BR_KEYS_HOLD;
    test_buttons=BR_PLUS_MINUS;sample(buf,&id);assert(!buf[1] && !br_keys.state.open);
    ticks+=999000000;sample(buf,&id);assert(!buf[1] && !br_keys.state.open);
    ticks+=1000000;sample(buf,&id);assert(!buf[1] && br_keys.state.open);
    sample(buf,&id);assert(br_keys.state.open);
    test_buttons=0;sample(buf,&id);test_buttons=BR_B;sample(buf,&id);assert(!br_keys.state.open);
    test_buttons=0;sample(buf,&id);
    iz_hud_keys=BR_KEYS_DEFAULT;
    // A real plus tap, then a staggered chord with an unrelated button.
    test_buttons=1u<<10; sample(buf,&id);assert(!buf[1]);
    ticks+=10000000;test_buttons=0;sample(buf,&id);assert(buf[1]==(1u<<10));
    sample(buf,&id);assert(!buf[1]);
    test_buttons=(1u<<11)|BR_A;sample(buf,&id);assert(buf[1]==BR_A);
    ticks+=18000000;
    test_buttons=BR_PLUS_MINUS;assert(batch(buf,17,&id)==17 && br_keys.state.open);
    for (int i=0;i<17;i++) assert(!buf[i*5+1]);
    test_buttons=BR_PLUS_MINUS;sample(buf,&id);assert(br_keys.state.open && !buf[1]);
    testing_menu=true;hud.crop=NULL;
    br_observe("nvnQueuePresentTexture",4,3,0);
    assert(hud.expanded && submitted==initial_submissions+1 && copies>submitted);
    // Fallback without texture views. The 720p source is centered at 1080p.
    assert(br_keys.state.h==720 && br_keys.y==180 && br_keys.x==320);
    assert(br_hit(&br_keys.state,1120-br_keys.x,325-br_keys.y)==BR_VISIBILITY);
    assert(br_hit(&br_keys.state,1120-br_keys.x,120-br_keys.y)==-1);
    test_buttons=0;sample(buf,&id);
    test_buttons=BR_D;sample(buf,&id);sample(buf,&id);assert(!buf[1] && br_keys.state.row==1);
    test_buttons=BR_A;sample(buf,&id);assert(!buf[1] && br_keys.state.page==BR_GRAPHICS_PAGE);
    test_buttons=BR_B;sample(buf,&id);assert(!buf[1] && br_keys.state.row==BR_VIDEO);
    test_buttons=BR_D;sample(buf,&id);assert(!buf[1] && br_keys.state.row==BR_SETTINGS);
    test_buttons=BR_A;sample(buf,&id);assert(!buf[1] && br_keys.state.row==BR_MODE_ROW);
    test_buttons=0;sample(buf,&id);
    test_buttons=BR_A;sample(buf,&id);assert(!buf[1] && br_keys.state.mode==1);
    test_buttons=BR_B;sample(buf,&id);assert(!buf[1] && br_keys.state.row==BR_SETTINGS);
    test_buttons=0;sample(buf,&id);
    test_buttons=BR_B;sample(buf,&id);assert(!buf[1] && !br_keys.state.open);
    test_buttons=0;sample(buf,&id);test_buttons=BR_A;sample(buf,&id);assert(buf[1]==BR_A);
    test_buttons=BR_PLUS_MINUS;sample(buf,&id);assert(br_keys.state.open);
    test_buttons=0;sample(buf,&id);test_buttons=BR_PLUS_MINUS;sample(buf,&id);assert(!br_keys.state.open && !buf[1]);
    test_buttons=1u<<11;sample(buf,&id);assert(!buf[1]);
    test_buttons=0;sample(buf,&id);assert(!buf[1]);
    buf[6]=BR_PLUS_MINUS;buf[11]=BR_A|(1u<<10);
    br_pad_samples(buf,3,&id);assert(!buf[6] && buf[11]==BR_A);
    test_buttons=1u<<10;sample(buf,&id);assert(!buf[1]);
    ticks+=46000000;sample(buf,&id);assert(buf[1]==(1u<<10));
    test_buttons=0;sample(buf,&id);test_buttons=BR_PLUS_MINUS;sample(buf,&id);assert(br_keys.state.open);
    ticks+=2000000000;test_buttons=BR_B;sample(buf,&id);assert(buf[1]==BR_B);
    br_observe("nvnQueuePresentTexture",4,3,0);assert(!br_keys.state.open);
}
static void readback(void *cmd,void *tex,void *view,const int *rect,u64 address,int flags) {
    assert(cmd && tex && !view && !flags && address>=hud.back_gpu);
    size_t off=address-hud.back_gpu,bytes=rect[3]*rect[4]*4;
    assert(off%BR_BLEND_PAGE==0 && bytes<=BR_BLEND_PAGE && off+bytes<=BR_BLEND_POOL);
    memset(background+off,0xff,bytes); readbacks++;
}
static unsigned uploads;
static void fake_basic(void *p){assert(p);}
static void fake_option(void *p,int i){assert(p && i>0);}
static void fake_dev(void *p,void *d){assert(p && d);}
static void fake_size(void *p,int w,int h){assert(p && w>0 && h>0);}
static void fake_stride(void *p,intptr_t s){assert(p && !(s%256));}
static void fake_store(void *p,void *pool,intptr_t offset){assert(p && pool && !(offset%4096));}
static u8 fake_view(void *t,void *p){assert(t && p);return 1;}
static void fake_blit(void *cmd,void *from,void *v,const int *a,void *to,void *view,const int *b,int flag){
    assert(cmd && from && to && !v && !view && flag==1);
    assert(a[3]>0 && a[4]>0 && b[3]>0 && b[4]>0);
    if(from==(void*)5){
        assert(a[0]>=0 && a[1]>=0 && a[0]+a[3]<=width(from) && a[1]+a[4]<=height(from));
        for(unsigned j=0;j<BR_HUD_PAGES;j++) if(to==hud.frames[j].scene) {
            assert(b[3]<=BR_STRIP_W && b[4]<=BR_HUD_H);
            memset(background+j*BR_BLEND_PAGE,0xff,BR_BLEND_PAGE);
            assert(b[4]==BR_HUD_H || b[4]==BR_HUD_GRAPH_H || b[4]==BR_STRIP_H || b[4]==BR_FPS_H);
            readbacks++;
            return;
        }
        assert(0);
    }
    assert(to==(void *)5 && b[0]>=0 && b[1]>=0 && b[0]+b[3]<=width(to) && b[1]+b[4]<=height(to));
    assert(a[0]>=0 && a[1]>=0 && a[0]+a[3]<=BR_SCREEN_W && a[1]+a[4]<=BR_SCREEN_H);
    if(a[4]==BR_REF_H){
        int sw=a[3]==BR_SIDE_W?br_fraction(BR_SIDE_W,width(to),BR_REF_W):width(to);
        assert(!b[0] && !b[1] && sw==b[3] && b[4]==height(to));
    } else if(a[1]==0) assert(a[0]>0 && b[0]>0);
    ++copies; ++uploads;
}
static void enable_linear(void){
    br_linear.defaults=br_linear.finish=fake_basic;
    br_linear.flags=br_linear.target=br_linear.format=br_linear.barrier=fake_option;
    br_linear.device=fake_dev; br_linear.size=fake_size; br_linear.stride=fake_stride;
    br_linear.storage=fake_store; br_linear.init=fake_view; br_linear.blit=fake_blit;
    br_linear.ready=true;
    for (unsigned j=0;j<BR_HUD_PAGES;++j) hud.frames[j].view_format=0;
    hud.back_gpu=UINT64_C(0x10000000);hud.readback=readback;
    readbacks=cache_calls=0;
}
static void test_sidebar(void) {
    br_keys.state=(BrMenu){0};
    iz_hud_sidebar=true;
    ticks+=16666667;
    br_observe("nvnQueuePresentTexture",4,3,0);
    br_pad_event(0,0,ticks);
    assert(br_pad_event(0,BR_PLUS_MINUS,ticks));
    unsigned before=copies;
    br_observe("nvnQueuePresentTexture",4,3,0);
    assert(hud.expanded && br_keys.state.sidebar && copies==before+1 && br_keys.state.w==666);
    BrTouch read=br_hud_controller("_ZN2nn3hid19GetTouchScreenStateILm16EEEvPNS0_16TouchScreenStateIXT_EEE");
    assert(read && !br_hud_controller("_ZN2nn3hid19GetTouchScreenStateILm99EEEvPNS0_16TouchScreenStateIXT_EEE"));
    uint32_t sample[164]={0};
    read(sample);finger=1;tx=95;ty=BR_ROW_Y+18;read(sample);assert(!sample[2]);
    finger=0;read(sample);assert(br_keys.state.hidden);
    finger=1;read(sample);ty+=70;read(sample);finger=0;read(sample);assert(br_keys.state.hidden);
    finger=2;read(sample);finger=0;read(sample);assert(br_keys.state.mode==4);
    tx=800;ty=189;finger=1;read(sample);finger=0;read(sample);assert(br_keys.state.hidden);
    tx=160;ty=BR_ROW_Y+BR_STEP*BR_VIDEO+18;
    finger=1;read(sample);finger=0;read(sample);
    assert(br_keys.state.page==BR_GRAPHICS_PAGE && br_keys.state.row==BR_CAP);
    ty=BR_ROW_Y+18;
    for(int i=0;i<2;++i){finger=1;read(sample);finger=0;read(sample);}
    br_observe("nvnQueuePresentTexture",4,3,0);assert(br_keys.state.cap==2);
    br_keys.state.cap=0; br_observe("nvnQueuePresentTexture",4,3,0);
    tx=220; ty=680;
    finger=1;read(sample);finger=0;read(sample);
    assert(br_keys.state.page==BR_HOME_PAGE && br_keys.state.row==BR_VIDEO);
    ty=BR_ROW_Y+BR_STEP*BR_SETTINGS+18;
    finger=1;read(sample);finger=0;read(sample);
    assert(br_keys.state.page==BR_VIEW_PAGE && br_keys.state.row==BR_MODE_ROW);
    assert(br_count(&br_keys.state)==6 && br_first(&br_keys.state)==BR_MODE_ROW);
    ty=BR_ROW_Y+BR_STEP*(BR_LAYOUT-BR_MODE_ROW)+18;
    finger=1;read(sample);finger=0;read(sample);
    br_observe("nvnQueuePresentTexture",4,3,0);
    assert(!br_keys.state.sidebar && br_keys.state.open);
    unsigned previous_reads=readbacks;
    for(int i=0;i<20;i++) {ticks+=16666667;br_observe("nvnQueuePresentTexture",4,3,0);}
    assert(readbacks==previous_reads);
    br_keys.state.row=BR_SETTINGS_BACK; br_action(&br_keys.state,false);
    assert(br_keys.state.page==BR_HOME_PAGE && br_keys.state.row==BR_SETTINGS);
    br_keys.state.row=BR_VIDEO; br_action(&br_keys.state,false);
    assert(br_count(&br_keys.state)==3 && br_first(&br_keys.state)==BR_CAP);
    slept=0;
    br_keys.state.row=BR_CAP; br_action(&br_keys.state,false);
    br_observe("nvnQueuePresentTexture",4,3,0);
    ticks+=10000000;br_observe("nvnQueuePresentTexture",4,3,0);
    assert(slept==23333333);
    br_defaults(&br_keys.state);
    br_observe("nvnQueuePresentTexture",4,3,0);assert(!hud.due);
    for(int side=0;side<=1;side++) for(int w=640;w<=4096;w+=160){
        br_keys.state.sidebar=side;
        BrMenu m=br_menu_frame(ticks,true,w,w*9/16,true);
        assert(m.w==(side?br_fraction(BR_SIDE_W,w,1280):w) && m.h==w*9/16);
        assert(br_hit(&m,(side?180:740)*w/1280,145*w/1280)==BR_VISIBILITY);
        assert(br_hit(&m,(side?350:1100)*w/1280,680*w/1280)==BR_DEFAULTS);
        assert(br_keys.x>=0 && br_keys.y>=0 && br_keys.x+m.w<=w && br_keys.y+m.h<=w*9/16);
    }
    br_pad_event(0,0,ticks);
    assert(br_pad_event(0,BR_B,ticks) && !br_keys.state.open);
    remembered=0;
    br_keys.state.hidden=true;
    br_observe("nvnQueuePresentTexture",4,3,0);
    assert(remembered==3*2+1);
    finger=1;read(sample);assert(sample[2]==1);
}
static void test_live(void) {
    int (*op)(void)=br_hud_controller("_ZN2nn2oe16GetOperationModeEv");
    int (*perf)(void)=br_hud_controller("_ZN2nn2oe18GetPerformanceModeEv");
    uint8_t (*pop)(uint32_t*)=br_hud_controller("_ZN2nn2oe25TryPopNotificationMessageEPj");
    assert(op && perf && pop && op()==1 && perf()==1);
    uint32_t msg=0;
    BrMenu m={.mode=3,.can_mode=true,.row=BR_CONSOLE};
    br_action(&m,false);assert(m.console==1 && op()==0 && perf()==0);
    real_message=75;
    assert(pop(&msg) && msg==75);
    assert(pop(&msg) && msg==30);assert(pop(&msg) && msg==31);assert(!pop(&msg));
    br_action(&m,false);assert(m.console==2 && op()==1);
    br_defaults(&m);assert(!m.console && op()==1 && m.mode==3 && m.opacity==75);
    br_keys.state=(BrMenu){0};
    br_pad_event(0,0,ticks);
    hud.readback=readback;hud.back_gpu=UINT64_C(0x10000000);
    format=0x3d;
    for(int pass=0;pass<2;pass++) {
        for(int i=0;i<7;i++){
            ticks+=16666667;
            br_observe("nvnQueuePresentTexture",4,3,0);
        }
        assert(readbacks==(unsigned)(pass+1)*7 && cache_calls==(unsigned)(pass+1)*4);
        format=0x25;
    }
    assert(br_glass_pixel(0xff000000,0xffffffff,75,false)==0xff404040);
    assert(br_glass_pixel(0xc0000000,0xffffffff,50,true)==0xe0080200);
    unsigned captured=readbacks;
    busy=1;br_observe("nvnQueuePresentTexture",4,3,0);assert(readbacks==captured);
    busy=0;
    assert(br_pad_event(0,BR_PLUS_MINUS,ticks));
    br_observe("nvnQueuePresentTexture",4,3,0);assert(readbacks==captured);
    // An SDK that never called the game's touchscreen getter.
    finger=0;br_last_touch=0;
    br_game_touch(NULL,0,16);assert(!br_last_touch);
    unsigned init=touch_init_calls;
    br_poll_touch(ticks+=20000000);
    assert(touch_init_calls==init && init==1);
    finger=1;tx=85;ty=BR_ROW_Y+26;br_poll_touch(ticks+=20000000);
    finger=0;br_poll_touch(ticks+=20000000);assert(br_keys.state.hidden);
    finger=1;tx=356;ty=675;br_poll_touch(ticks+=20000000);
    finger=0;br_poll_touch(ticks+=20000000);assert(!br_keys.state.hidden && br_keys.state.row==0);
    assert(br_hit(&br_keys.state,122,990)==BR_SELECT && br_hit(&br_keys.state,310,990)==BR_BACK);
    BrMenu side={.sidebar=true,.w=444,.h=720};
    for (int layout=0;layout<=1;layout++) {
        const int left=bv_left(layout), end=left+bv_span(layout);
        assert(bv_key_x(layout,0)==left && bv_key_x(layout,3)-BR_GAP==end);
        for(int i=0;i<3;i++) {
            const int a=bv_key_x(layout,i), b=bv_key_x(layout,i+1)-BR_GAP;
            assert(bv_key_hit(layout,a,BR_KEYS_Y)==i);
            assert(bv_key_hit(layout,b-1,BR_KEYS_Y+BR_ROW_H-1)==i);
            assert(bv_key_hit(layout,b,BR_KEYS_Y)==-1 && bv_key_hit(layout,a-1,BR_KEYS_Y)==-1);
        }
    }
    assert(br_hit(&side,20,BR_ROW_Y+BR_ROW_H-1)==BR_VISIBILITY);
    for(int i=0;i<BR_GAP;i++) assert(br_hit(&side,20,BR_ROW_Y+BR_ROW_H+i)==-1);
    assert(br_hit(&side,151,675)==-1 && br_hit(&side,350,650)==-1);
    assert(br_hit(&side,350,675)==BR_DEFAULTS && br_hit(&side,350,705)==-1);
    assert(br_pad_event(0,0,ticks));
    br_keys.state.row=BR_SETTINGS; br_action(&br_keys.state,false);
    br_keys.state.row=BR_OPACITY;assert(br_pad_event(0,BR_A,ticks) && br_keys.state.opacity==100);
    assert(br_pad_event(0,BR_Y,ticks) && br_keys.state.opacity==75);
    assert(br_pad_event(0,BR_B,ticks) && !br_keys.state.open);
    hud.readback=NULL;hud.back_gpu=0;
    puts("PASS touch fallback, Y, tap defaults, real messages first, console mode, cached 8/10-bit HUD blends.");
}
static void test_trace(void) {
    char msg[1536];
    br_trace_begin(1,0);
    assert(!br_trace_sample(msg,sizeof msg,16000,0,0));
    for (unsigned i=0;i<20;i++) br_trace_note(2+i,"queue",i,false);
    br_trace_note(23,"window",0,true);
    assert(br_trace_sample(msg,sizeof msg,25,0,0));
    assert(strstr(msg,"initialization refused") && strstr(msg,"queue 5\n") &&
           !strstr(msg,"queue 4\n") && strstr(msg,"window 0"));
    assert(!br_trace_sample(msg,sizeof msg,100,0,0));
    assert(!br_trace_sample(msg,sizeof msg,120,1,0));
    br_trace_begin(1000,1);
    assert(!br_trace_sample(msg,sizeof msg,5999,0,0));
    assert(br_trace_sample(msg,sizeof msg,6000,0,0) && strstr(msg,"no observed presents"));
    assert(!br_trace_sample(msg,sizeof msg,8100,0,0));
    br_trace_present(9000); br_trace_size(1920,1080);
    assert(br_trace_sample(msg,sizeof msg,13000,0,0) && strstr(msg,"surface 1920x1080"));
    assert(br_trace_sample(msg,sizeof msg,13001,0,1) && strstr(msg,"present calls 1, returned 0"));
    assert(!br_trace_sample(msg,sizeof msg,13002,1,1));
    br_trace_begin(1,0);
    uint64_t ms=100;
    for(unsigned i=0;i<401;i++) {
        br_trace_present(ms); br_trace_return();
        ms+=33;
    }
    assert(br_trace_metrics()==33 && br_timeline.count==304);
    br_trace_present(ms+3001);
    assert(!br_trace_metrics() && !br_timeline.count);
    ms+=3001;
    for(unsigned i=0;i<100;i++) br_trace_present(ms+=i%10?16:50);
    assert((br_trace_metrics()&65535)==50 && br_trace_metrics()>>16>=7);
    for(unsigned i=0;i<800;i++) br_trace_present(ms+=16);
    assert(br_trace_metrics()==16);
    assert(br_trace_take());
    br_trace_present(ms+5000);
    assert(!br_trace_sample(msg,sizeof msg,ms+6000,1,1));
    br_trace_drop();
    assert(br_trace_metrics()==16);
    br_trace_begin(ms+8000,1);
    assert(!br_trace_metrics());
    puts("PASS graphics trace retention, terminal and opt-in output, contention, 10s p95 and slow frames");
}
typedef struct { int l,t,r,b; } LabelRect;
typedef struct { int width,height,count; LabelRect rect[40]; } GridTest;
static void grid_fill(void *ctx,int x,int y,int w,int h,uint32_t ink) {
    GridTest *g=ctx;
    (void)ink;
    assert(x>=0 && y>=0 && x+w<=g->width && y+h<=g->height);
}
static void grid_label(void *ctx,int x,int y,int size,const char *s,uint32_t ink,uint32_t bg) {
    GridTest *g=ctx;
    (void)bg;
    int w=br_text_width(size,s);
    grid_fill(ctx,x,y,w,size,ink);
    for(int i=0;i<g->count;i++) {
        LabelRect r=g->rect[i];
        assert(r.r<=x || r.l>=x+w || r.t>=y+size || r.b<=y);
    }
    assert(g->count<40);
    g->rect[g->count++]=(LabelRect){x,y,x+w,y+size};
}
static void test_grid(void) {
    const int sizes[][2]={{BR_FPS_W,BR_FPS_H},{BR_STRIP_W,BR_STRIP_H},{BR_HUD_W,BR_HUD_GRAPH_H},{BR_HUD_W,BR_HUD_FULL_H},{1280,720}};
    for(int classic=0;classic<2;classic++) for(int i=0;i<5;i++) for(int scale=1024;scale<=3072;scale+=512) {
        BrStats s={.classic=classic,.cpu=100,.gpu=100,.fps=120,.ms=1000,.memory=12288,.used=1023,
                   .limit=1024,.mode="Docked (charging)",.timing=0xffff0100u,.width=3840,.height=2160};
        s.history[0]=61;
        GridTest g={0};
        BrPaint p={&g,scale,0,0,grid_fill,grid_label,br_text_width};
        g.width=bv_px(&p,sizes[i][0]);g.height=bv_px(&p,sizes[i][1]);
        if(i==4) bv_header(&p,&s,"In-game menu",0,classic);
        else bv_panel(&p,&s,sizes[i][0],sizes[i][1],0);
        assert(g.count>=(i>=3?20:2));
    }
    puts("PASS 50 HUD layouts: panel bounds and non-overlapping labels");
}
int main(int argc,char **argv) {
    test_grid();
    test_trace();
    (void)argv;
    for(int h=32;h<=352;h++) {
        int y=0;
        while(y<h) {
            int cut=0,rows=br_band(y,h,14,&cut);
            assert(rows>0 && y+rows<=h);
            for(int j=0;j<rows;j++) assert(br_inset(y+j,h,14)==cut);
            assert((y>0 && y+rows<h) || cut>0);
            y+=rows;
        }
        assert(y==h);
    }
    assert(!br_panel_report("NO MEMORY for unrelated work"));
    assert(strstr(br_panel_report("[overlay] HUD allocation failed"),"memory"));
    assert(strstr(br_panel_report("[overlay] Driver cannot initialize"),"failed"));
    assert(strstr(br_panel_report("[overlay] ready (the pool"),"initialized"));
    BrMeter m={0};
    for (unsigned i=0;i<=1800;++i) br_meter_tick(&m,1+UINT64_C(16666667)*i);
    assert(m.valid && m.fps==60 && m.frame_ms==17 && !m.cursor && m.history[59]==60);
    assert(!br_meter_tick(&m,m.last+4000000000) && !m.valid);
    uint32_t pixels[112*28];
    br_render_panel((BrPanel){pixels,112,28,false,false,false,0},&m,1920,1080,false);
    assert(pixels[0]==0xff301d13 && pixels[111]==0xff301d13);
    BrPanel rgb10={pixels,112,28,false,false,true,0};
    br_fill(rgb10,0,0,112,28,0xff0000);
    br_dot(rgb10,0,0,0x0000ff);
    assert(pixels[0]==0xfff00000 && pixels[112*28-1]==0xc00003ff);
    assert(br_pixel(rgb10,0xffffff)==0xffffffff);
    assert(!br_graphics((void *)1));
    hud.status=1;
    hud.address=1;
    hud.width=width;hud.height=height;hud.format=getformat;hud.begin=begin;hud.end=end;
    hud.command_memory=command;hud.control_memory=control;hud.copy=copy;
    hud.submit=submit;hud.fence=fence;hud.flush=flush;hud.wait=wait_frame;hud.release=release;
    u64 textures[]={5,6};
    br_observe("nvnWindowBuilderSetDevice",1,2,0);
    br_observe("nvnWindowBuilderSetTextures",1,2,(u64)textures);
    br_observe("nvnWindowInitialize",3,1,0);
    for (unsigned i=0;i<3;i++) {
        ticks+=16666667;
        br_observe("nvnQueuePresentTexture",4,3,0);
    }
    assert(submitted==3 && !released && fenced==3 && copies>3);
    busy=1;
    for(unsigned i=0;i<30;i++){ ticks+=16666667; br_observe("nvnQueuePresentTexture",4,3,0); }
    assert(submitted==3 && hud.meter.memory_mib==6000 && !released);
    busy=0;
    br_observe("nvnQueuePresentTexture",4,3,0);
    assert(submitted==4 && released==1);
    br_observe("nvnQueuePresentTexture",4,3,2);
    format=0x55;
    br_observe("nvnQueuePresentTexture",4,3,0);
    br_linear.finish=retire_view;
    for(unsigned i=0;i<BR_HUD_PAGES;i++) {
        hud.frames[i].upload_ok=hud.frames[i].scene_ok=true;
    }
    blocked_fence=hud.frames[0].sync;
    br_observe("nvnWindowFinalize",7,0,0);
    assert(released==1 && !retired_views);
    br_observe("nvnWindowFinalize",3,0,0);
    assert(hud.frames[0].handle && hud.frames[0].scene_ok && hud.frames[0].upload_ok);
    assert(retired_views==4 && released==3 && !hud.textures[0]);
    br_observe("nvnWindowFinalize",3,0,0);
    assert(retired_views==4 && released==3);
    blocked_fence=NULL;
    // The pending page can only be reclaimed once its fence signals.
    assert(br_retire_command(&hud.frames[0]));
    br_close_views(&hud.frames[0]);
    assert(retired_views==6 && released==4);
    format=0x25;
    br_observe("nvnQueuePresentTexture",4,3,0);
    assert(submitted==4 && released==4);
    // Window recreated at the same address. No SetTextures call for the next builder.
    hud.crop=cropped;
    for (queried=0;queried<=9;queried+=9) {
        br_observe("nvnWindowBuilderSetDevice",9,2,0);
        br_observe("nvnWindowInitialize",3,9,0);
        br_observe("nvnQueuePresentTexture",4,3,0);
        assert(submitted==4);
    }
    queried=3;
    br_observe("nvnWindowBuilderSetDevice",9,2,0);
    br_observe("nvnWindowInitialize",3,9,0);
    assert(hud.generation==2 && hud.texture_count==3);
    int types[]={0x37,0x6d,0x99,0x9b,0x3d};
    for (unsigned i=0;i<5;++i) {
        format=types[i];br_observe("nvnQueuePresentTexture",4,3,0);
        assert(submitted==5+i);
    }
    // Alternate 8- and 10-bit formats with a live panel on the same window
    // address. No copy is allowed until the next successful initialization.
    for (unsigned i=0;i<16;i++) {
        unsigned before=submitted, generation=hud.generation;
        br_observe("nvnWindowFinalize",3,0,0);
        br_observe("nvnQueuePresentTexture",4,3,0);
        assert(!hud.window && before==submitted);
        br_observe("nvnWindowBuilderSetDevice",9,2,0);
        br_observe("nvnWindowInitialize",3,9,0);
        format=i%2 ? 0x25 : 0x99;
        ticks+=16666667;
        br_observe("nvnQueuePresentTexture",4,3,0);
        assert(hud.generation==generation+1 && submitted==before+1 && hud.sent==1);
    }
    assert(!strcmp(br_panel_report("[overlay] HUD initialized.\n[overlay] First panel submitted"),"Last run: panel submitted"));
    test_controls();
    enable_linear();
    test_sidebar();
    for(patch_count=1;patch_count<=IZ_IPS_LIMIT;++patch_count) {
        BrMenu m={.page=BR_HOME_PAGE,.row=BR_PATCHES,.mode=3,.open=true,.sidebar=true,.w=444,.h=720};
        assert(br_count(&m)==6);
        br_action(&m,false);
        assert(m.page==BR_PATCH_PAGE && br_first(&m)==BR_END);
        int seen=0;
        while(seen<patch_count){
            assert(br_count(&m)<=8);
            for(unsigned j=0;j<br_patch_visible(&m);++j) {
                m.row=(unsigned)br_hit(&m,80,BR_ROW_Y+BR_STEP*j+16);
                br_action(&m,false);
                assert(requested==seen++);
            }
            if(seen<patch_count) {m.row=BR_END+br_patch_visible(&m); br_action(&m,false);}
        }
        m.row=BR_END+br_count(&m)-1; br_action(&m,false);
        assert(m.page==BR_HOME_PAGE && m.row==BR_PATCHES);
    }
    patch_count=0;
    enable_linear();
    test_live();
    // A hidden startup still has a heartbeat. Nothing is submitted until
    // the shortcut opens the menu. Closing it must not turn on the panel.
    iz_hud_visible=false;
    memset(&br_keys,0,sizeof br_keys);
    const unsigned prior=submitted;
    ticks+=16666667;
    br_observe("nvnQueuePresentTexture",4,3,0);
    assert(br_keys.state.hidden && !br_keys.state.open && submitted==prior);
    assert(br_pad_event(0,BR_PLUS_MINUS,ticks));
    br_observe("nvnQueuePresentTexture",4,3,0);
    assert(br_keys.state.open && submitted==prior+1);
    assert(br_pad_event(0,0,ticks));
    assert(br_pad_event(0,BR_B,ticks));
    br_observe("nvnQueuePresentTexture",4,3,0);
    assert(!br_keys.state.open && br_keys.state.hidden && submitted==prior+1);
    assert(br_pad_event(0,0,ticks));
    assert(br_pad_event(0,BR_PLUS_MINUS,ticks));
    assert(br_pad_event(0,0,ticks));
    assert(br_pad_event(0,BR_A,ticks));
    assert(!br_keys.state.hidden);
    assert(br_pad_event(0,0,ticks));
    assert(br_pad_event(0,BR_B,ticks));
    br_observe("nvnQueuePresentTexture",4,3,0);
    assert(submitted==prior+2);
    assert(flushes==submitted);
    test_measure();
    if (argc>1) preview();
    puts("30 s graph, pause, pixel bounds, pool rotation, busy GPU, unknown format and closed window passed.");
}
