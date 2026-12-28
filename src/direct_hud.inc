// SPDX-License-Identifier: GPL-2.0-only
// Included by the existing Direct NVN observer. Only the loader thread
// allocates the backing storage. No graphics waits on the present path.
#include "direct_hud.h"
#include "overlay_design.h"
#include "direct_hud_pad.inc"
#include "direct_hud_draw.inc"

typedef struct {
    _Alignas(64) u8 commands[1024], sync[256], control[16384];
    uint64_t stamp;
    uint64_t layout;
    unsigned view_w, view_h, generation;
    u64 handle, sampled_at;
    int read_x,read_y,view_format;
    bool upload_ok,scene_ok;
    _Alignas(64) u8 upload[256],scene[256];
} BrFrame;
static struct {
    int lock, status;
    u64 builder, texture_builder, pending_device, pending[8], device, window, textures[8], address;
    unsigned slow_paints;
    unsigned count, texture_count, page, generation, sent, warned, stalls, pauses;
    void (*crop)(void *,int *);
    bool upper, expanded, view_changed;
    BrMeter meter;
    BrFrame frames[BR_HUD_PAGES];
    _Alignas(64) u8 pool[1024],back_pool[1024];
    u64 back_gpu;
    unsigned console,glass_w,glass_h,limit;
    uint64_t glass_layout,due;
    uint64_t glass_stamp;
    void (*readback)(void *,void *,void *,const int *,u64,int);
    int (*width)(void *), (*height)(void *), (*format)(void *);
    void (*begin)(void *);
    u64 (*end)(void *);
    void (*command_memory)(void *,void *,intptr_t,size_t);
    void (*control_memory)(void *,void *,size_t);
    void (*copy)(void *,u64,void *,void *,const int *,int);
    void (*submit)(void *,int,const u64 *);
    void (*fence)(void *,void *,int,int);
    void (*flush)(void *);
    unsigned (*wait)(void *,u64);
    void (*release)(void *,u64);
} hud;

#include "direct_hud_surface.inc"

static bool br_graphics(void *dev) {
    void (*defaults)(void *), (*device)(void *,void *), (*storage)(void *,void *,size_t), (*flags)(void *,int);
    u8 (*pool)(void *,void *), (*cmd)(void *,void *), (*sync)(void *,void *);
    u64 (*address)(void *);
    int (*origin)(void *);
#define BR_PROC(dst,name) do { dst=real_get(dev, "nvn" #name); if (!(dst)) return false; } while (0)
    BR_PROC(defaults,MemoryPoolBuilderSetDefaults);
    BR_PROC(device,MemoryPoolBuilderSetDevice);
    BR_PROC(storage,MemoryPoolBuilderSetStorage);
    BR_PROC(flags,MemoryPoolBuilderSetFlags);
    BR_PROC(pool,MemoryPoolInitialize);
    BR_PROC(address,MemoryPoolGetBufferAddress);
    BR_PROC(cmd,CommandBufferInitialize);
    BR_PROC(sync,SyncInitialize);
    BR_PROC(origin,DeviceGetWindowOriginMode);
    BR_PROC(hud.width,TextureGetWidth);
    BR_PROC(hud.height,TextureGetHeight);
    BR_PROC(hud.format,TextureGetFormat);
    BR_PROC(hud.begin,CommandBufferBeginRecording);
    BR_PROC(hud.end,CommandBufferEndRecording);
    BR_PROC(hud.command_memory,CommandBufferAddCommandMemory);
    BR_PROC(hud.control_memory,CommandBufferAddControlMemory);
    BR_PROC(hud.copy,CommandBufferCopyBufferToTexture);
    BR_PROC(hud.submit,QueueSubmitCommands);
    BR_PROC(hud.fence,QueueFenceSync);
    BR_PROC(hud.flush,QueueFlush);
    BR_PROC(hud.wait,SyncWait);
    BR_PROC(hud.release,DeviceFinalizeCommandHandle);
#undef BR_PROC
    _Alignas(64) u8 builder[256]={0};
    defaults(builder);
    device(builder,dev);
    storage(builder,iz_hud_storage,iz_hud_menu?BR_SCREEN_POOL:BR_HUD_POOL);
    flags(builder,0x22); // CPU uncached, GPU cached
    if (!pool(hud.pool,builder)) return false;
    hud.address=address(hud.pool);
    hud.readback=real_get(dev,"nvnCommandBufferCopyTextureToBuffer");
    if (iz_hud_blend && hud.readback) {
        memset(builder,0,sizeof builder);
        defaults(builder); device(builder,dev);
        storage(builder,iz_hud_blend,BR_BLEND_POOL);
        flags(builder,0x24); // Cached CPU reads, cached GPU writes.
        if (pool(hud.back_pool,builder)) hud.back_gpu=address(hud.back_pool);
    }
    nx2_log("[overlay] Panel transparency %s.\n",hud.back_gpu?"available":"unavailable");
    br_surface_init(dev);
    hud.upper=origin(dev)==1;
    hud.crop=real_get(dev, "nvnWindowGetCrop");
    for (unsigned i=0;i<BR_HUD_PAGES;++i)
        if (!cmd(hud.frames[i].commands,dev) || !sync(hud.frames[i].sync,dev)) return false;
    return hud.address!=0;
}

// The SDK may submit a copy of a window builder or configure it internally.
// Query it while it is still alive. A closed window never lends its textures
// to the next one, even when the SDK reuses the same address.
static void br_window(u64 window,u64 builder) {
    if (!window || !builder || builder!=hud.builder || !hud.pending_device) return;
    if (hud.device && hud.pending_device!=hud.device && hud.status) {
        nx2_log("[overlay] Graphics device changed. Skipping incompatible window.\n");
        return;
    }
    const u64 device=hud.pending_device;
    unsigned n=builder==hud.texture_builder ? hud.count : 0;
    u64 found[8]={0};
    if (n) memcpy(found,hud.pending,n*sizeof *found);
    else {
        int (*count)(void *)=real_get((void *)device,"nvnWindowBuilderGetNumTextures");
        void *(*texture)(void *,int)=real_get((void *)device,"nvnWindowBuilderGetTexture");
        int total=count && texture ? count((void *)builder) : 0;
        if (total>0 && total<=8) {
            n=(unsigned)total;
            for (unsigned i=0;i<n;++i) found[i]=(u64)texture((void *)builder,(int)i);
        }
        nx2_log("[overlay] Builder query: %u textures.\n",(u64)n);
    }
    hud.count=0;
    hud.texture_builder=0;
    hud.builder=0;
    if (!n) {
        if (window==hud.window) hud.window=0;
        nx2_log("[overlay] No display textures for this window.\n");
        return;
    }
    hud.device=device;
    hud.window=window;
    memcpy(hud.textures,found,sizeof found);
    hud.texture_count=n;
    hud.sent=hud.warned=hud.stalls=hud.pauses=0;
    hud.due=0;
    ++hud.generation;
    nx2_log("[overlay] Window %u: %u textures.\n",(u64)hud.generation,(u64)n);
}

static void br_present(u64 queue, u64 window, unsigned index) {
    if (hud.status<0 || !queue || window!=hud.window || index>=hud.texture_count || !hud.textures[index]) return;
    void *tex=(void *)hud.textures[index];
    if (!hud.status) {
        if (iz_hud_display_w && iz_hud_display_h)
            nx2_log("[overlay] System default at launch %ux%u.\n",(u64)iz_hud_display_w,(u64)iz_hud_display_h);
        hud.status=br_graphics((void *)hud.device)?1:-1;
        if (hud.status>0) nx2_log("[overlay] HUD initialized. In-game menu %s, performance HUD %s.\n",
                                 iz_hud_menu?"on":"off", iz_hud_visible?"on":"off");
        if (hud.status<0) {
            nx2_log("[overlay] Driver cannot initialize the performance panel. Continuing without it.\n");
            return;
        }
    }
    const int format=hud.format(tex);
    const bool bgra=format>=0x99 && format<=0x9c;
    if (!bgra && format!=0x25 && format!=0x37 && format!=0x38 && format!=0x6d && format!=0x3d) {
        if (!(hud.warned & 1)) nx2_log("[overlay] Unsupported display format %x.\n",(u64)format);
        hud.warned|=1;
        return;
    }
    const int width=hud.width(tex), height=hud.height(tex);
    if (width<1 || height<1 || width>16384 || height>16384) return;
    int v[4]={0};
    if (hud.crop) hud.crop((void *)window,v);
    if (v[0]<0 || v[1]<0 || v[2]<=0 || v[3]<=0 || v[2]>width || v[3]>height ||
        v[0]>width-v[2] || v[1]>height-v[3]) {
        v[0]=v[1]=0; v[2]=width; v[3]=height;
    }
    if (!hud.sent && !(hud.warned & 2)) {
        nx2_log("[overlay] Format %x, surface %ux%u, visible %u,%u %ux%u, top-first %u.\n",
            (u64)format,(u64)width,(u64)height,(u64)v[0],(u64)v[1],(u64)v[2],(u64)v[3],(u64)hud.upper);
        hud.warned|=2;
    }
    br_trace_size((unsigned)v[2],(unsigned)v[3]);
    const uint64_t now=armTicksToNs(armGetSystemTick());
    const bool screen=iz_hud_menu && v[2]>=640 && v[3]>=360 && v[2]<=4096 && v[3]<=2304;
    BrMenu m=br_menu_frame(now,screen,v[2],v[3],hud.back_gpu!=0);
    if (!m.mode) return;
    // The title owns its acquired images and display interval. Only pace
    // CPU submissions here. Never reconfigure an in-flight window.
    br_limit(m.cap,now);
    if (m.cap<sizeof br_caps/sizeof *br_caps) br_observe_limit(br_caps[m.cap]);
    if (hud.console!=m.console) {
        hud.console=m.console;
        nx2_log("[overlay] Console mode requested: %s (%s).\n",m.console==1?"handheld":m.console==2?"docked":"system",
                br_real_pop?"notify":"on query");
    }
    if (hud.expanded!=m.open) {
        if (!m.open && (m.mode!=iz_game_hud_mode || m.sidebar!=iz_hud_sidebar || hud.view_changed)) {
            extern void iz_overlay_request(unsigned,int);
            iz_overlay_request(m.mode,m.sidebar);
            hud.view_changed=true;
        }
        hud.expanded=m.open;
        nx2_log("[overlay] Menu %s.\n",m.open?"opened":"closed");
    }
    if (br_meter_tick(&hud.meter,now)) {
        u64 bytes=0;
        if (!svcGetInfo(&bytes,InfoType_UsedMemorySize,CUR_PROCESS_HANDLE,0))
            hud.meter.memory_mib=(unsigned)(bytes>>20);
        u64 held=0,limit=0;
        if (!svcGetInfo(&limit,31,CUR_PROCESS_HANDLE,0) && !svcGetInfo(&held,32,CUR_PROCESS_HANDLE,0)) {
            hud.meter.graphics_limit=(unsigned)(limit>>20);
            hud.meter.graphics_mib=(unsigned)(held>>20);
        }
    }
    if (m.hidden && !m.open) return;
    BrFrame *frame=&hud.frames[hud.page];
    if (!br_retire_command(frame)) {
        if (++hud.stalls==3 && ++hud.pauses<=3)
            nx2_log("[overlay] HUD paused after 3 busy GPU fences. Game rendering continues.\n");
        if (hud.stalls==60 && hud.pauses<=3) nx2_log("[overlay] GPU fence busy for 60 frames.\n");
        if (hud.stalls>=3) br_menu_frame(0,false,0,0,false);
        return;
    }
    hud.stalls=0;
    const size_t page=iz_hud_menu?BR_SCREEN_PAGE:BR_HUD_PAGE;
    const size_t offset=hud.page*page, capture=hud.page*BR_BLEND_PAGE;
    hud.page=(hud.page+1)%BR_HUD_PAGES;
    br_views(frame,format,offset,capture);
    bool scaled=frame->upload_ok;
    int w=m.open?(m.sidebar?BR_SIDE_W:BR_REF_W):m.mode==1?BR_FPS_W:m.mode==2?BR_STRIP_W:BR_HUD_W;
    int h=m.open?BR_REF_H:m.mode==1?BR_FPS_H:m.mode==2?BR_STRIP_H:m.mode==4?BR_HUD_FULL_H:BR_HUD_GRAPH_H;
    // A native 1080p sidebar fits in the existing 720p page. Rasterize
    // directly into it, avoiding a second interpolation of the small font.
    if (iz_hud_menu && m.open && m.sidebar && m.w>=BR_SIDE_W &&
        m.h>BR_REF_H && m.h<=1080 && (size_t)m.w*m.h<=BR_SCREEN_W*BR_SCREEN_H) {
        scaled=false;
        w=m.w; h=m.h;
    }
    if (!scaled && m.open && (w>m.w || h>m.h)) {
        int scale=m.w*1024/w;
        if(scale>m.h*1024/h) scale=m.h*1024/h;
        w=w*scale/1024; h=h*scale/1024;
    }
    int dw=scaled?br_fraction(w,v[2],BR_REF_W):w, dh=scaled?br_fraction(h,v[3],BR_REF_H):h;
    if (!m.open && (dw+32>v[2] || dh+32>v[3])) return;
    if (m.open && (dw!=m.w || dh!=m.h)) br_touch_extent(dw,dh);
    const int pitch=scaled?(iz_hud_menu?BR_SCREEN_W:BR_STRIP_W):w;
    BrPanel panel={(uint32_t *)((u8 *)iz_hud_storage+offset),(unsigned)w,(unsigned)h,!hud.upper,bgra,format==0x3d,(unsigned)pitch};
    const int margin=scaled?br_fraction(16,v[2],BR_REF_W):16;
    const int dx=m.open ? (m.sidebar?0:(v[2]-dw)/2) : m.corner==1 || m.corner==2 ? v[2]-dw-margin : margin;
    const int top=m.open ? (v[3]-dh)/2 : m.corner>=2 ? v[3]-dh-margin : margin;
    const int rect[6]={v[0]+dx,v[1]+(hud.upper?top:v[3]-dh-top),0,dw,dh,1};
    const bool glass=!m.open && m.can_blend && m.opacity<100 && (frame->scene_ok || (!scaled && !m.open && hud.readback));
    const uint64_t layout=(m.page==BR_PATCH_PAGE?
        ((uint64_t)iz_ips_revision()<<47 | (uint64_t)m.patch_offset<<41):0) |
        (uint64_t)m.cap<<38 | (uint64_t)m.page<<35 |
        (uint64_t)scaled<<34 | (uint64_t)m.opacity<<25 | m.console<<23 | (unsigned)format<<15 |
        m.mode<<12 | m.corner<<10 | m.row<<5 | m.sidebar<<3 | m.graphics<<2 | m.open<<1 | m.hidden;
    const int sample_w=w, sample_h=h;
    const int read_pitch=frame->scene_ok?BR_STRIP_W:w;
    const bool match=frame->generation==hud.generation && frame->read_x==rect[0] && frame->read_y==rect[1] &&
        frame->view_w==(unsigned)v[2] && frame->view_h==(unsigned)v[3];
    uint32_t *under=glass?(uint32_t *)((u8 *)iz_hud_blend+capture):NULL;
    const bool fresh=glass && match && frame->sampled_at && now-frame->sampled_at<500000000 &&
        frame->layout==layout;
    if (fresh) armDCacheFlush(under,(size_t)read_pitch*sample_h*4);
    if (glass) {
        BrPanel layer=panel;
        layer.pixels=(uint32_t *)((u8 *)iz_hud_blend+BR_BLEND_POOL);
        layer.pitch=w;
        if (hud.glass_layout!=layout || hud.glass_stamp!=hud.meter.since ||
            hud.glass_w!=(unsigned)v[2] || hud.glass_h!=(unsigned)v[3]) {
            br_render_panel(layer,&hud.meter,v[2],v[3],m.graphics);
            hud.glass_layout=layout; hud.glass_stamp=hud.meter.since;
            hud.glass_w=v[2]; hud.glass_h=v[3];
        }
        const uint32_t bg=br_pixel(layer,BR_PANEL);
        for(int y=0;y<h;++y) {
            uint32_t *to=panel.pixels+y*pitch, *from=layer.pixels+y*w;
            if (!fresh) memcpy(to,from,w*4);
            else for (int x=0;x<w;++x) to[x]=from[x]==bg ?
                br_glass_pixel(bg,under[y*read_pitch+x],m.opacity,layer.ten_bit):from[x];
        }
    } else if (frame->sampled_at || !match || frame->layout!=layout || frame->stamp!=hud.meter.since) {
        if (m.open) br_screen(panel,&m,&hud.meter,v[2],v[3]);
        else br_render_panel(panel,&hud.meter,v[2],v[3],m.graphics);
    }
    frame->stamp=hud.meter.since;
    frame->layout=layout; frame->generation=hud.generation;
    frame->view_w=v[2]; frame->view_h=v[3]; frame->read_x=rect[0]; frame->read_y=rect[1];
    frame->sampled_at=0;
    void *cmd=frame->commands;
    hud.command_memory(cmd,hud.pool,offset+page-65536,65536);
    hud.control_memory(cmd,frame->control,sizeof frame->control);
    hud.begin(cmd);
    if (glass) {
        if (frame->scene_ok) {
            const int dst[6]={0,0,0,sample_w,sample_h,1};
            br_linear.barrier(cmd,0x31);
            br_linear.blit(cmd,tex,NULL,rect,frame->scene,NULL,dst,1);
        } else hud.readback(cmd,tex,NULL,rect,hud.back_gpu+capture,0);
        frame->sampled_at=now;
    }
    br_place(frame,tex,offset,rect,w,h,m.open?0:14,scaled);
    frame->handle=hud.end(cmd);
    if (!frame->handle) {
        hud.status=-1;
        br_menu_frame(0,false,0,0,false);
        nx2_log("[overlay] Panel command recording failed.\n");
        return;
    }
    hud.submit((void *)queue,1,&frame->handle);
    hud.fence((void *)queue,frame->sync,0,0);
    hud.flush((void *)queue);
    if (!hud.sent++) nx2_log("[overlay] First panel submitted for window %u.\n",(u64)hud.generation);
}

static void br_observe(const char *name,u64 a,u64 b,u64 c) {
    if (__atomic_exchange_n(&hud.lock,1,__ATOMIC_ACQUIRE)) return;
    if (!strcmp(name,"nvnWindowBuilderSetDevice")) {
        hud.builder=a;
        hud.pending_device=b;
    } else if (!strcmp(name,"nvnWindowBuilderSetTextures")) {
        hud.texture_builder=a;
        unsigned n=(unsigned)b;
        hud.count=c && n<=8 ? n : 0;
        if (hud.count) memcpy(hud.pending,(const void *)c,hud.count*sizeof(u64));
    } else if (!strcmp(name,"nvnWindowInitialize")) {
        br_window(a,b);
    } else if (!strcmp(name,"nvnWindowFinalize") && a && a==hud.window) {
        hud.window=0;
        hud.texture_count=0;
        memset(hud.textures,0,sizeof hud.textures);
        hud.due=0;
        for (unsigned i=0;i<BR_HUD_PAGES;++i) {
            BrFrame *f=&hud.frames[i];
            if (br_retire_command(f)) br_close_views(f);
        }
        br_menu_frame(0,false,0,0,false);
    } else if (!strncmp(name,"nvnQueuePresentTexture",22)) br_present(a,b,(unsigned)c);
    __atomic_store_n(&hud.lock,0,__ATOMIC_RELEASE);
}
