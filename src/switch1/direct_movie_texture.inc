// SPDX-License-Identifier: GPL-2.0-only
#include "direct_movie_rgb.h"
// The decoder and its queue share one serialized, short-lived loan. Only
// take unused tail pages. No game pool can be moved or partially reclaimed.
enum { BR_VIDEO_RESERVE = 128u << 20, BR_VIDEO_COMMAND = 256u << 10,
       BR_VIDEO_QUEUE = 4u << 20 };
static struct {
    u8 *base;
    size_t cursor, capacity;
    unsigned pages;
    void *live[16];
    bool fenced, poisoned;
} br_loan;

static bool br_video_reserve_tail(unsigned bytes) {
    if (br_loan.base || br_loan.poisoned) return false;
    const unsigned need = bytes / BR_POOL_ALIGNMENT;
    nx2_spin_lock(&br_pools.lock);
    unsigned n = br_pools.pages;
    bool ok = br_pools.storage && n >= need;
    for (unsigned i = 0; ok && i < need; ++i) ok = !br_pools.owners[n-1-i];
    if (ok) {
        br_loan.pages = n;
        br_loan.capacity = bytes;
        br_pools.pages -= need;
        br_loan.base = br_pools.storage + br_pools.pages * BR_POOL_ALIGNMENT;
    }
    nx2_spin_unlock(&br_pools.lock);
    return ok;
}

bool br_video_borrow(unsigned width, unsigned height) {
    // libounce VP9 work, input, images, upload and queue.
    return br_video_reserve_tail(width<=1280 && height<=720 ? 80u<<20 : BR_VIDEO_RESERVE);
}

bool br_video_borrow_output(void) {
    // The game's SDK owns the decoder. One 8 MiB scratch buffer plus
    // an RGBA staging area, queue and alignment, with no decoder work area.
    return br_video_reserve_tail(24u<<20);
}

// libounce withholds free if the service has not returned the work memory.
void *br_video_alloc(size_t alignment, size_t bytes) {
    if (!br_loan.base || !bytes || !alignment || alignment > (2u<<20) ||
        (alignment & (alignment - 1))) return NULL;
    const size_t pad = -(uintptr_t)(br_loan.base + br_loan.cursor) & (alignment - 1);
    const size_t at = br_loan.cursor + pad;
    if (at >= br_loan.capacity || bytes > br_loan.capacity - at) return NULL;
    for (unsigned i = 0; i < 16; ++i) if (!br_loan.live[i]) {
        br_loan.cursor = at + bytes;
        return br_loan.live[i] = br_loan.base + at;
    }
    return NULL;
}

void br_video_free(void *ptr) {
    if (!ptr) return;
    for (unsigned i = 0; i < 16; ++i) if (br_loan.live[i] == ptr) {
        br_loan.live[i] = NULL;
        return;
    }
    br_loan.poisoned = true;
}

void br_video_return(void) {
    if (!br_loan.base) return;
    for (unsigned i = 0; i < 16; ++i) if (br_loan.live[i]) br_loan.poisoned = true;
    if (br_loan.fenced || br_loan.poisoned) {
        nx2_log("[movie] VP9 transfer storage retained until exit\n");
        return;
    }
    nx2_spin_lock(&br_pools.lock);
    br_pools.pages = br_loan.pages;
    nx2_spin_unlock(&br_pools.lock);
    memset(&br_loan, 0, sizeof br_loan);
}

// NVN calls run with the player's thread context. Use an independent upload
// queue. A client Sync can be passed through even for GPU-only textures.
typedef struct {
    _Alignas(64) u8 pool[512], cmd[512], sync[512], queue[16384], control[65536];
    void *device, *storage, *queue_store;
    u64 address;
    unsigned width_px, height_px;
    bool queue_ok, pool_ok, cmd_ok, sync_ok;
    int (*width)(const void *), (*height)(const void *), (*format)(const void *);
    void (*begin)(void *);
    void (*add_cmd)(void *,void *,s64,size_t);
    void (*add_ctrl)(void *,void *,size_t);
    void (*copy)(void *,u64,void *,const void *,const int *,int);
    u64 (*end)(void *);
    void (*submit)(void *,int,const u64 *);
    void (*fence)(void *,void *,int,int);
    void (*flush)(void *);
    int (*wait)(const void *,u64);
    void (*destroy_queue)(void *), (*destroy_pool)(void *), (*destroy_cmd)(void *), (*destroy_sync)(void *);
} BrVideoUpload;
static BrVideoUpload br_upload;

void br_texture_close(void) {
    BrVideoUpload *v = &br_upload;
    if (br_loan.fenced) return; // A late GPU completion still owns every allocation.
    if (v->queue_ok) v->destroy_queue(v->queue);
    if (v->sync_ok) v->destroy_sync(v->sync);
    if (v->cmd_ok) v->destroy_cmd(v->cmd);
    if (v->pool_ok) v->destroy_pool(v->pool);
    br_video_free(v->queue_store);
    br_video_free(v->storage);
    memset(v,0,sizeof *v);
}

bool br_texture_open(unsigned w, unsigned h) {
    BrVideoUpload *v = &br_upload;
    void *device = fps_device;
    if (!real_get || !device || v->queue_ok || !w || !h || w > 1920 || h > 1080) return false;
#define BR_FN(member, symbol) if (!(v->member = real_get(device, "nvn" symbol))) return false
    BR_FN(width,"TextureGetWidth");
    BR_FN(height,"TextureGetHeight");
    BR_FN(format,"TextureGetFormat");
    BR_FN(begin,"CommandBufferBeginRecording");
    BR_FN(add_cmd,"CommandBufferAddCommandMemory");
    BR_FN(add_ctrl,"CommandBufferAddControlMemory");
    BR_FN(copy,"CommandBufferCopyBufferToTexture");
    BR_FN(end,"CommandBufferEndRecording");
    BR_FN(submit,"QueueSubmitCommands");
    BR_FN(fence,"QueueFenceSync");
    BR_FN(flush,"QueueFlush");
    BR_FN(wait,"SyncWait");
    BR_FN(destroy_queue,"QueueFinalize");
    BR_FN(destroy_cmd,"CommandBufferFinalize");
    BR_FN(destroy_pool,"MemoryPoolFinalize");
    BR_FN(destroy_sync,"SyncFinalize");
#undef BR_FN
#define BR_GET(symbol) real_get(device, "nvn" symbol)
    void (*q_defaults)(void *) = BR_GET("QueueBuilderSetDefaults");
    void (*q_device)(void *,void *) = BR_GET("QueueBuilderSetDevice");
    size_t (*q_size)(void *) = BR_GET("QueueBuilderGetQueueMemorySize");
    void (*q_storage)(void *,void *,size_t) = BR_GET("QueueBuilderSetQueueMemory");
    int (*q_init)(void *,const void *) = BR_GET("QueueInitialize");
    void (*p_defaults)(void *) = BR_GET("MemoryPoolBuilderSetDefaults");
    void (*p_device)(void *,void *) = BR_GET("MemoryPoolBuilderSetDevice");
    void (*p_storage)(void *,void *,size_t) = BR_GET("MemoryPoolBuilderSetStorage");
    void (*p_flags)(void *,int) = BR_GET("MemoryPoolBuilderSetFlags");
    int (*p_init)(void *,const void *) = BR_GET("MemoryPoolInitialize");
    u64 (*p_address)(const void *) = BR_GET("MemoryPoolGetBufferAddress");
    int (*c_init)(void *,void *) = BR_GET("CommandBufferInitialize");
    int (*s_init)(void *,void *) = BR_GET("SyncInitialize");
#undef BR_GET
    if (!q_defaults || !q_device || !q_size || !q_storage || !q_init ||
        !p_defaults || !p_device || !p_storage || !p_flags || !p_init || !p_address || !c_init || !s_init)
        return false;
    v->device = device;
    v->width_px = w;
    v->height_px = h;
    _Alignas(64) u8 qb[1024] = {0}, pb[512] = {0};
    q_defaults(qb);
    q_device(qb,device);
    const size_t bytes = q_size(qb);
    const size_t pool = (BR_VIDEO_COMMAND + w*h*4 + 0xffffu) & ~0xffffu;
    if (!bytes || bytes > BR_VIDEO_QUEUE) return false;
    v->queue_store = br_video_alloc(65536,bytes);
    v->storage = br_video_alloc(65536,pool);
    if (!v->queue_store || !v->storage) goto fail;
    memset(v->queue_store,0,bytes);
    memset(v->storage,0,pool);
    q_storage(qb,v->queue_store,bytes);
    if (!(q_init(v->queue,qb)&255)) goto fail;
    v->queue_ok = true;
    p_defaults(pb);
    p_device(pb,device);
    p_storage(pb,v->storage,pool);
    p_flags(pb,0x02 | 0x20);
    if (!(p_init(v->pool,pb)&255)) goto fail;
    v->pool_ok = true;
    v->address = p_address(v->pool);
    if (!v->address || !(c_init(v->cmd,device)&255)) goto fail;
    v->cmd_ok = true;
    if (!(s_init(v->sync,device)&255)) goto fail;
    v->sync_ok = true;
    return true;
fail:
    br_texture_close();
    return false;
}

static inline u32 br_channel(int x) {
    return x <= 0 ? 0u : x >= 65280 ? 255u : (u32)x >> 8;
}

// These are already decoded hardware planes. Pack two adjacent pixels per
// chroma sample into the destination texture's channel order.
static void br_pack_texture(u32 *out, const u8 *y, unsigned ys, const u8 *uv, unsigned uvs,
                            unsigned w, unsigned h, bool bgr) {
    const bool hd = h >= 720;
    for (unsigned j=0; j<h; ++j) {
        const u8 *row = y + (size_t)ys*j, *chroma = uv + (size_t)uvs*(j/2);
        for (unsigned i=0; i<w; i+=2) {
            const int u = chroma[i]-128, v = chroma[i+1]-128;
            const int r = (hd ? 459 : 409)*v, b = (hd ? 541 : 516)*u;
            const int g = hd ? -55*u -136*v : -100*u -208*v;
            for (int p=0; p<2; ++p) {
                const int l = 298*(row[i+p]-16) + 128;
                *out++ = 0xff000000u | br_channel(l+(bgr?b:r)) |
                    (br_channel(l+g)<<8) | (br_channel(l+(bgr?r:b))<<16);
            }
        }
    }
}

static u64 br_pack_time;
u64 br_texture_pack_ticks(void) { return br_pack_time; }
static bool br_texture_send(const BrVP9Picture *planar,void *texture, void *device, void *sync, const u8 *y, unsigned ys,
                       const u8 *uv, unsigned uvs, unsigned w, unsigned h) {
    BrVideoUpload *v = &br_upload;
    if (!v->sync_ok || !texture || (device && device != v->device) || !y || !uv ||
        w!=v->width_px || h!=v->height_px || ((w|h)&1) || ys<w || uvs<(planar?w/2:w) || ys>16384 || uvs>16384 ||
        br_loan.fenced || v->width(texture)!=(int)w || v->height(texture)!=(int)h) return false;
    const int format = v->format(texture);
    const bool bgr = format>=0x99 && format<=0x9c;
    if (!bgr && format!=0x25 && format!=0x37 && format!=0x38 && format!=0x6d) {
        nx2_log("[movie] VP9 unsupported texture format %x\n",(u64)format);
        return false;
    }
    u32 *dst=(u32 *)((u8 *)v->storage + BR_VIDEO_COMMAND);
    if (planar) {
        const u64 start=armGetSystemTick();
        br_pack_planar(dst,planar,w,h,bgr);
        br_pack_time=armGetSystemTick()-start;
    }
    else br_pack_texture(dst,y,ys,uv,uvs,w,h,bgr);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    const int box[6] = {0,0,0,(int)w,(int)h,1};
    v->add_cmd(v->cmd,v->pool,0,BR_VIDEO_COMMAND);
    v->add_ctrl(v->cmd,v->control,sizeof v->control);
    v->begin(v->cmd);
    v->copy(v->cmd,v->address+BR_VIDEO_COMMAND,texture,NULL,box,0);
    const u64 list = v->end(v->cmd);
    if (!list) return false;
    br_loan.fenced = true;
    v->submit(v->queue,1,&list);
    if (sync) v->fence(v->queue,sync,0,0);
    v->fence(v->queue,v->sync,0,0);
    v->flush(v->queue);
    const int rc = v->wait(v->sync,150000000ull);
    if (rc!=0 && rc!=1) return false;
    br_loan.fenced = false;
    return true;
}


bool br_texture_submit(void *texture,void *device,void *sync,const u8 *y,unsigned ys,
                       const u8 *uv,unsigned uvs,unsigned w,unsigned h) {
    return br_texture_send(NULL,texture,device,sync,y,ys,uv,uvs,w,h);
}

bool br_texture_planar(void *texture,void *device,void *sync,const BrVP9Picture *pic,
                       unsigned w,unsigned h) {
    if (!pic || !pic->plane[2] || pic->pitch[2]<w/2 || pic->pitch[2]>16384) return false;
    return br_texture_send(pic,texture,device,sync,pic->plane[0],pic->pitch[0],
                           pic->plane[1],pic->pitch[1],w,h);
}
