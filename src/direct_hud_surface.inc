// SPDX-License-Identifier: GPL-2.0-only
// One pair of linear texture views per in-flight page. Rebind only after
// the page fence has signaled. No game texture or render target is changed.
static struct {
    void (*defaults)(void *),(*device)(void *,void *),(*flags)(void *,int),(*target)(void *,int);
    void (*format)(void *,int),(*size)(void *,int,int),(*stride)(void *,intptr_t),(*storage)(void *,void *,intptr_t);
    u8 (*init)(void *,void *);
    void (*finish)(void *),(*barrier)(void *,int);
    void (*blit)(void *,void *,void *,const int *,void *,void *,const int *,int);
    bool ready;
} br_linear;
static void br_surface_init(void *dev) {
#define GET(field,name) do { br_linear.field=real_get(dev,"nvn" #name); if(!br_linear.field) return; } while(0)
    GET(defaults,TextureBuilderSetDefaults);
    GET(device,TextureBuilderSetDevice);
    GET(flags,TextureBuilderSetFlags);
    GET(target,TextureBuilderSetTarget);
    GET(format,TextureBuilderSetFormat);
    GET(size,TextureBuilderSetSize2D);
    GET(stride,TextureBuilderSetStride);
    GET(storage,TextureBuilderSetStorage);
    GET(init,TextureInitialize);
    GET(finish,TextureFinalize);
    GET(blit,CommandBufferCopyTextureToTexture);
    GET(barrier,CommandBufferBarrier);
#undef GET
    br_linear.ready=true;
}

static bool br_surface_view(void *tex,void *pool,size_t offset,int width,int height,int format) {
    _Alignas(64) u8 b[256]={0};
    br_linear.defaults(b); br_linear.device(b,(void *)hud.device);
    br_linear.flags(b,0x10); br_linear.target(b,1);
    br_linear.format(b,format); br_linear.size(b,width,height);
    br_linear.stride(b,width*4); br_linear.storage(b,pool,offset);
    return br_linear.init(tex,b)!=0;
}
// A page can still be queued after the game closes its window. Never
// destroy views, recycle uploads or clear a handle on a busy/error result.
static bool br_retire_command(BrFrame *f) {
    if (!f->handle) return true;
    const unsigned status=hud.wait(f->sync,0);
    if (status!=0 && status!=1) return false;
    hud.release((void *)hud.device,f->handle);
    f->handle=0;
    return true;
}
static void br_close_views(BrFrame *f) {
    if (f->upload_ok) br_linear.finish(f->upload);
    if (f->scene_ok) br_linear.finish(f->scene);
    f->upload_ok=f->scene_ok=false;
    f->view_format=0;
    f->sampled_at=0;
    f->generation=0;
}
static void br_views(BrFrame *f,int format,size_t offset,size_t capture) {
    if (!br_linear.ready || f->view_format==format) return;
    br_close_views(f);
    f->view_format=format;
    f->upload_ok=br_surface_view(f->upload,hud.pool,offset,
        iz_hud_menu?BR_SCREEN_W:BR_STRIP_W,iz_hud_menu?BR_SCREEN_H:BR_HUD_H,format);
    f->scene_ok=f->upload_ok && hud.back_gpu &&
        br_surface_view(f->scene,hud.back_pool,capture,BR_STRIP_W,BR_HUD_H,format);
    f->sampled_at=0; f->generation=0;
    nx2_log("[overlay] Relative sizing %s, panel readback %s.\n",
            f->upload_ok?"available":"unavailable",f->scene_ok?"available":"unavailable");
}

static void br_place(BrFrame *f,void *tex,size_t offset,const int rect[6],int w,int h,int radius,bool scaled) {
    void *cmd=f->commands;
    if (scaled) br_linear.barrier(cmd,0x31);
    for (int y=0;y<h;) {
        int cut=0, rows=radius?br_band(y,h,radius,&cut):h;
        if (scaled) {
            const int a[6]={cut,y,0,w-2*cut,rows,1};
            const int inset=br_fraction(cut,rect[3],w), t=br_fraction(y,rect[4],h);
            const int b[6]={rect[0]+inset,rect[1]+t,0,rect[3]-2*inset,br_fraction(y+rows,rect[4],h)-t,1};
            if (b[4]>0) br_linear.blit(cmd,f->upload,NULL,a,tex,NULL,b,1);
        } else {
            const int b[6]={rect[0]+cut,rect[1]+y,0,w-2*cut,rows,1};
            hud.copy(cmd,hud.address+offset+4*(y*w+cut),tex,NULL,b,0);
        }
        y+=rows;
    }
}

// One bounded sleep at most. Drop stale timing after pauses and stalls.
static void br_limit(unsigned cap,uint64_t now) {
    if (!cap || cap>=sizeof br_caps/sizeof *br_caps) { hud.due=0; return; }
    uint64_t period=UINT64_C(1000000000)/br_caps[cap];
    if (hud.limit!=cap || !hud.due || now>=hud.due+period || hud.due>now+period) hud.due=now;
    if (hud.due>now) svcSleepThread((int64_t)(hud.due-now));
    hud.due+=period; hud.limit=cap;
}
