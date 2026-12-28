// SPDX-License-Identifier: GPL-2.0-only
// SDK-managed VP9 decoding for hosts where opening another graphics root
// failed. The SDK keeps the stream, timestamps, input and completion events.
// Only the output destination changes: NV12 in a client buffer, then NVN.
enum { RAM_NV12=4, RAM_CLIENT_BUFFER=1, RAM_BYTES=8<<20 };
bool br_video_borrow_output(void);
typedef struct {
    int (*find)(const void *,const char *,int *);
    void *(*texture)(const void *), *(*device)(const void *), *(*sync)(const void *);
    void (*buffer_init)(void *,void *,u64), (*buffer_exit)(void *);
    void (*format_init)(void *), (*format_exit)(void *);
    int (*size)(const void *), (*offset)(const void *);
    u32 (*copy)(void *,int,void *);
    u32 (*copy_format)(void *,int,void *,void *);
    u32 (*get_format)(void *,int,void *);
    u32 (*release)(void *,int);
} BrRamMethods;

static struct {
    void *owner;
    BrRamMethods api;
    u8 *scratch;
    int w,h;
    u64 consumed,eos;
    bool ready,delivered,failed,acquired;
    // Private, aligned storage for the SDK's opaque Buffer and MediaData.
    // Construct and destroy using the same library, never read their fields.
    _Alignas(64) u8 buffer[4096],format[4096];
} br_ram;

static bool movie_ram_owner(void *self) {
    return self && __atomic_load_n(&br_ram.owner,__ATOMIC_ACQUIRE)==self;
}

static bool movie_ram_attach(void *self) {
    BrRamMethods api={
        .find=nx2_symbol("_ZNK5movie9MediaData9FindInt32EPKcPi"),
        .texture=nx2_symbol("_ZNK5movie6Buffer4BaseEv"),
        .device=nx2_symbol("_ZNK5movie6Buffer9GetNvnDevEv"),
        .sync=nx2_symbol("_ZNK5movie6Buffer10GetNvnSyncEv"),
        .buffer_init=nx2_symbol("_ZN5movie6BufferC1EPvm"),
        .buffer_exit=nx2_symbol("_ZN5movie6BufferD1Ev"),
        .format_init=nx2_symbol("_ZN5movie9MediaDataC1Ev"),
        .format_exit=nx2_symbol("_ZN5movie9MediaDataD1Ev"),
        .size=nx2_symbol("_ZNK5movie6Buffer4SizeEv"),
        .offset=nx2_symbol("_ZNK5movie6Buffer6OffsetEv"),
        .copy=MOVIE_ORIGINAL("15GetOutputBufferEiPNS_6BufferE"),
        .copy_format=MOVIE_ORIGINAL("15GetOutputBufferEiPNS_6BufferEPNS_9MediaDataE"),
        .get_format=MOVIE_ORIGINAL("21GetOutputBufferFormatEiPNS_9MediaDataE"),
        .release=MOVIE_ORIGINAL("24ReleaseOutputBufferIndexEi"),
    };
    if (!self || !api.find || !api.texture || !api.device || !api.sync ||
        !api.buffer_init || !api.buffer_exit || !api.format_init || !api.format_exit ||
        !api.size || !api.offset || !api.release || (!api.copy_format && !(api.copy && api.get_format))) {
        nx2_log("[movie] VP9 missing SDK buffer methods\n");
        return false;
    }
    movie_take(&movie_lock);
    bool attached=false;
    if (!br_ram.owner && !movie_decoder.owner && br_video_borrow_output()) {
        br_ram.scratch=br_video_alloc(65536,RAM_BYTES);
        if (br_ram.scratch) {
            br_ram.api=api;
            __atomic_store_n(&br_ram.owner,self,__ATOMIC_RELEASE);
            attached=true;
        } else br_video_return();
    }
    movie_give(&movie_lock);
    return attached;
}

static void movie_ram_close(void *self) {
    if (!movie_ram_owner(self)) return;
    movie_take(&movie_lock);
    if (movie_ram_owner(self)) {
        __atomic_store_n(&br_ram.owner,NULL,__ATOMIC_RELEASE);
        br_texture_close();
        br_video_free(br_ram.scratch);
        br_video_return();
        br_ram.scratch=NULL;
        br_ram.w=br_ram.h=0;
        br_ram.ready=br_ram.failed=br_ram.delivered=br_ram.acquired=false;
        br_ram.eos=br_ram.consumed=0;
    }
    movie_give(&movie_lock);
}

static void movie_ram_reset(void *self) {
    movie_take(&movie_lock);
    if (movie_ram_owner(self)) br_ram.consumed=br_ram.eos=0;
    movie_give(&movie_lock);
}

static u32 movie_ram_fail(const char *stage,u32 rc) {
    if (!br_ram.failed) {
        nx2_log("[movie] VP9 transfer failed at SDK RAM %s rc=%x\n",stage,(u64)rc);
        movie_memory("SDK RAM failure");
    }
    br_ram.failed=true;
    return rc;
}

static u32 movie_ram_configure(void *self,void *format) {
    int w=0,h=0;
    if (!format) return MV_INVALID;
    movie_take(&movie_lock);
    if (!movie_ram_owner(self)) { movie_give(&movie_lock); return MV_BAD_STATE; }
    br_ram.api.find(format,"width",&w);
    br_ram.api.find(format,"height",&h);
    if (w<=0 || h<=0 || w>1920 || h>1080 || ((w|h)&1) ||
        (br_ram.ready && (br_ram.w!=w || br_ram.h!=h))) {
        u32 rc=movie_ram_fail("dimensions",MV_INVALID);
        movie_give(&movie_lock);
        return rc;
    }
    br_ram.w=w;
    br_ram.h=h;
    br_ram.consumed=br_ram.eos=0;
    movie_give(&movie_lock);
    u32 (*configure)(void *,void *)=MOVIE_ORIGINAL("9ConfigureEPNS_9MediaDataE");
    u32 rc=configure(self,format);
    nx2_log("[movie] VP9 SDK RAM configure %ux%u rc=%x\n",(u64)w,(u64)h,(u64)rc);
    movie_memory("SDK configured");
    return rc;
}

static void movie_ram_acquired(void *self,int index,u32 flags) {
    if (index<0 || index>=64) return;
    const u64 bit=1ull<<index;
    movie_take(&movie_lock);
    if (movie_ram_owner(self)) {
        if (!br_ram.acquired) {
            br_ram.acquired=true;
            nx2_log("[movie] VP9 SDK RAM first output index=%u flags=%x\n",(u64)index,(u64)flags);
        }
        br_ram.consumed &= ~bit;
        br_ram.eos=(br_ram.eos&~bit) | ((flags&MV_EOS) ? bit : 0);
    }
    movie_give(&movie_lock);
}

// A texture read releases its index. Some players also issue an explicit
// release. Suppress the latter until the SDK actually reissues that index.
static u32 movie_ram_release(void *self,int index) {
    if (index<0 || index>=64) return MV_INVALID;
    movie_take(&movie_lock);
    u32 rc=MV_BAD_STATE;
    if (movie_ram_owner(self)) {
        u64 bit=1ull<<index;
        rc=(br_ram.consumed&bit) ? 0 : br_ram.api.release(self,index);
        if (!rc) br_ram.consumed|=bit;
    }
    movie_give(&movie_lock);
    return rc;
}

static int movie_ram_field(const void *fmt,const char *key,int fallback) {
    int n=0;
    return br_ram.api.find(fmt,key,&n) ? n : fallback;
}

static u32 movie_ram_upload(void *texture,void *device,void *sync,void *fmt,int offset,int size) {
    const int w=br_ram.w,h=br_ram.h;
    if (w<=0 || h<=0 || size<=0 || offset<0 || size>RAM_BYTES || offset>RAM_BYTES-size)
        return movie_ram_fail("buffer range",MV_INVALID);
    const int ys=movie_ram_field(fmt,"nv12-y-stride",movie_ram_field(fmt,"stride",w));
    const int cs=movie_ram_field(fmt,"nv12-uv-stride",ys);
    const int slice=movie_ram_field(fmt,"slice-height",h);
    const int y=movie_ram_field(fmt,"nv12-y-offset",0);
    if (ys<w || cs<w || ys>16384 || cs>16384 || slice<h || slice>4096 || y<0 || y>size)
        return movie_ram_fail("plane layout",MV_INVALID);
    const int uv=movie_ram_field(fmt,"nv12-uv-offset",y+slice*ys);
    if (y+(h-1)*ys+w>uv || uv>size || (h/2-1)*cs+w>size-uv)
        return movie_ram_fail("plane bounds",MV_INVALID);
    if (!br_ram.ready) {
        nx2_log("[movie] VP9 SDK RAM picture bytes=%u pitch=%u/%u offset=%u/%u\n",
                (u64)size,(u64)ys,(u64)cs,(u64)y,(u64)uv);
        movie_memory("SDK decoded");
        if (!br_texture_open(w,h)) return movie_ram_fail("upload queue",MV_BAD_STATE);
        br_ram.ready=true;
    }
    const u8 *src=br_ram.scratch+offset;
    if (!br_texture_submit(texture,device,sync,src+y,ys,src+uv,cs,w,h))
        return movie_ram_fail("texture upload",MV_BAD_STATE);
    if (!br_ram.delivered) {
        br_ram.delivered=true;
        nx2_log("[movie] VP9 transfer texture delivered\n");
        movie_memory("SDK presented");
    }
    return 0;
}

static u32 movie_ram_picture(void *self,int i,void *buffer,void *format) {
    if (!buffer || i<0 || i>=64) return MV_INVALID;
    movie_take(&movie_lock);
    if (!movie_ram_owner(self) || br_ram.failed || (br_ram.consumed&(1ull<<i))) {
        movie_give(&movie_lock);
        return MV_BAD_STATE;
    }
    BrRamMethods *api=&br_ram.api;
    void *dst=api->texture(buffer),*device=api->device(buffer),*sync=api->sync(buffer);
    void *fmt=format ? format : br_ram.format;
    if (!format) api->format_init(fmt);
    api->buffer_init(br_ram.buffer,br_ram.scratch,RAM_BYTES);
    u32 rc;
    if (api->copy_format) rc=api->copy_format(self,i,br_ram.buffer,fmt);
    else {
        rc=api->get_format(self,i,fmt);
        if (!rc) rc=api->copy(self,i,br_ram.buffer);
    }
    if (!rc) {
        int n=api->size(br_ram.buffer),off=api->offset(br_ram.buffer);
        // Never pass the game's texture object as writable pixel storage.
        if (n || !(br_ram.eos&(1ull<<i))) {
            if (api->texture(br_ram.buffer)!=br_ram.scratch) rc=movie_ram_fail("buffer owner",MV_INVALID);
            else rc=movie_ram_upload(dst,device,sync,fmt,off,n);
        }
    } else movie_ram_fail("frame copy",rc);
    api->buffer_exit(br_ram.buffer);
    if (!format) api->format_exit(fmt);
    u32 release=api->release(self,i);
    if (!release) br_ram.consumed|=1ull<<i;
    else if (!rc) rc=movie_ram_fail("release",release);
    movie_give(&movie_lock);
    return rc;
}
