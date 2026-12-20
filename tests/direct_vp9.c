// SPDX-License-Identifier: GPL-2.0-only
// Real Direct adapter and texture queue, simulated hardware and NVN calls.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>


typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int64_t s64;
typedef struct { void *base; u64 capacity; int bytes; } Buffer;
typedef struct { int w, h, rate, stride, offset; bool raw; } Format;
static bool vp9=true, fail_alloc;
static int ctor,dtor,signals[256],num,restored;
static void *events[4];
static unsigned remote=64;
static bool br_remote_memory(u64 *limit,u64 *used) {
    *limit=(u64)remote<<20;
    *used=19u<<20;
    return true;
}
typedef struct { void *mem; u32 n; } VideoDecoder;
typedef struct { unsigned codec,width,height,frame_rate,image_count,tiling,max_sample_size; } VideoDecoderConfig;
typedef struct { u32 width,height,tiling; s64 timestamp_ns; const u8 *planes[2]; unsigned pitches[2]; } VideoFrame;
enum { ViddecCodec_Vp9=1, ViddecTilingMode_PitchLinear=1, BR_POOL_ALIGNMENT=65536 };
static u32 send_rc,get_rc,submitted,released;
static s64 pts;
static u32 native_setup(void *obj,void *cfg) { assert(obj && cfg); return 55; }
static u32 native_events(void *obj,void **ev) { assert(obj && ev==events); ++restored; return 0; }
static struct { u32 lock; u8 *storage; unsigned pages; u64 owners[3072]; } br_pools;
static void nx2_spin_lock(u32 *lock) { assert(!*lock); *lock=1; }
static void nx2_spin_unlock(u32 *lock) { assert(*lock); *lock=0; }
static int dev,client,texture,format=0x25,wait_rc,uploads;
static void *fps_device=&dev;
static void *get_device(const void *p) { assert(p); return &dev; }
static void *get_sync(const void *p) { assert(p); return &client; }
static void *fake_get(void *,const char *);
static void *(*real_get)(void *,const char *) = fake_get;
static void nx2_log(const char *s, ...) { (void)s; }
#include "switch1/direct_movie_texture.inc"
static void one(void *o) {assert(o);}
static void two(void *o,void *p) {assert(o && p);}
static size_t queue_size(void *o) {assert(o);return 1<<20;}
static int init(void *o,const void *p) {assert(o && p);return 1;}
static int init2(void *o,void *p) {assert(o && p);return 1;}
static void allocate(void *o,void *s,size_t n) {assert(o && s && n);}
static void set_flags(void *o,int n) {assert(o && n);}
static u64 begin_addr(const void *o) {assert(o);return 0x800000;}
static void add_mem(void *o,void *m,s64 a,size_t n) {assert(o && m && !a && n==BR_VIDEO_COMMAND);}
static int width(const void *o) {assert(o==&texture);return 1920;}
static int height(const void *o) {assert(o==&texture);return 1080;}
static int get_fmt(const void *o) {assert(o==&texture);return format;}
static u64 finish(void *o) {assert(o);return 54321;}
static void copy(void *o,u64 a,void *tex,const void *view,const int *box,int flags) {
    assert(o && a==0x800000+BR_VIDEO_COMMAND && tex==&texture && !view && !flags);
    assert(box[3]==1920 && box[4]==1080 && box[5]==1);
    ++uploads;
}
static void submit(void *q,int count,const u64 *items) {assert(q && count==1 && items[0]==54321);}
static void fence(void *q,void *sync,int mode,int flags) {assert(q && sync && !mode && !flags);}
static int wait_gpu(const void *s,u64 ns) {assert(s && ns && ns<=250000000);return wait_rc;}
static void *fake_get(void *d,const char *s) {
    assert(d==&dev);
    #define NV(name,fn) if (!strcmp(s,"nvn" name)) return fn
    NV("TextureGetWidth",width); NV("TextureGetHeight",height); NV("TextureGetFormat",get_fmt);
    NV("QueueBuilderGetQueueMemorySize",queue_size); NV("MemoryPoolGetBufferAddress",begin_addr);
    NV("MemoryPoolInitialize",init); NV("QueueInitialize",init); NV("CommandBufferInitialize",init2);
    NV("SyncInitialize",init2); NV("SyncWait",wait_gpu); NV("QueueFenceSync",fence);
    NV("CommandBufferAddControlMemory",allocate); NV("CommandBufferAddCommandMemory",add_mem);
    NV("QueueBuilderSetQueueMemory",allocate); NV("MemoryPoolBuilderSetStorage",allocate);
    NV("QueueBuilderSetDevice",two); NV("MemoryPoolBuilderSetDevice",two); NV("MemoryPoolBuilderSetFlags",set_flags);
    NV("CommandBufferCopyBufferToTexture",copy); NV("QueueSubmitCommands",submit); NV("CommandBufferEndRecording",finish);
    return one;
}
static int videoDecoderCreate(VideoDecoder *d,const VideoDecoderConfig *cfg) {
    assert(cfg->codec==1 && cfg->image_count==4 && cfg->width==1920 && cfg->height==1080);
    if (fail_alloc) return 27;
    d->mem=br_video_alloc(4096,80u<<20);
    assert(d->mem);
    return 0;
}
static int videoDecoderSubmit(VideoDecoder *d,const void *p,size_t n,s64 ts,bool last,u64 timeout) {
    (void)last;
    assert(d && p && n && timeout && timeout<=100000000);
    pts=ts; ++submitted;
    return send_rc;
}
static int videoDecoderGetFrame(VideoDecoder *d,VideoFrame *f,u64 timeout) {
    static u8 y[1920*1080], uv[1920*540];
    assert(d && timeout && timeout<=250000000);
    if (get_rc) return get_rc;
    *f=(VideoFrame){.width=1920,.height=1080,.timestamp_ns=pts,.tiling=1,.planes={y,uv},.pitches={1920,1920}};
    return 0;
}
static void videoDecoderReleaseFrame(VideoDecoder *d,VideoFrame *f) {
    assert(d && f->width); ++released; *f=(VideoFrame){0};
}
static int videoDecoderFlush(VideoDecoder *d) {assert(d);return 0;}
static void videoDecoderClose(VideoDecoder *d) {br_video_free(d->mem);d->mem=NULL;}
static void *nx2_through_host(void *p) { return p; }
static int br_player_vp9(void) { return vp9; }
static void movie_take(u32 *lock) { assert(!*lock); *lock = 1; }
static void movie_give(u32 *lock) { assert(*lock); *lock = 0; }
static void signal_event(void *ev) {
    int index = (void **)ev - events;
    assert(index >= 0 && index < 4 && num < 256);
    signals[num++] = index;
}
static void construct(void *obj, int type, int fmt, int mode, int priority) {
    assert(obj && type && fmt && mode && priority == 7); ++ctor;
}
static void destroy(void *obj) { assert(obj); ++dtor; }
static u32 native_start(void *obj) { assert(obj); return 42; }
static void set_data(void *b, void *data, u64 n) { *(Buffer *)b = (Buffer){data,n,0}; }
static void set_range(void *b, int offset, int n) {
    assert(!offset && n >= 0 && (u64)n <= ((Buffer *)b)->capacity);
    ((Buffer *)b)->bytes = n;
}
static void *base(const void *b) { return ((const Buffer *)b)->base; }
static u64 capacity(const void *b) { return ((const Buffer *)b)->capacity; }
static int find_int(const void *p, const char *key, int *out) {
    const Format *f = p;
    *out = !strcmp(key, "height") ? f->h : !strcmp(key, "width") ? f->w : f->rate;
    return 1;
}
static void set_int(void *p, const char *key, int n) {
    Format *f = p;
    if (!strcmp(key,"width")) f->w = n;
    if (!strcmp(key,"height")) f->h = n;
    if (!strcmp(key,"frame-rate")) f->rate = n;
    if (!strcmp(key,"nv12-uv-offset")) f->offset = n;
    if (!strcmp(key,"nv12-uv-stride")) f->stride = n;
}
static void set_string(void *p, const char *key, const char *value) {
    ((Format *)p)->raw = !strcmp(key,"mime") && !strcmp(value,"video/raw");
}
static void *nx2_symbol(const char *name) {
    if (strstr(name, "Configure")) return native_setup;
    if (strstr(name, "RegisterClientEvents")) return native_events;
    if (strstr(name, "GetNvnDev")) return get_device;
    if (strstr(name, "GetNvnSync")) return get_sync;
    if (strstr(name, "SignalEvent")) return signal_event;
    if (strstr(name, "DecoderC1")) return construct;
    if (strstr(name, "DecoderD")) return destroy;
    if (strstr(name, "5StartEv")) return native_start;
    if (strstr(name, "SetDataAndCapacity")) return set_data;
    if (strstr(name, "SetRange")) return set_range;
    if (strstr(name, "4BaseEv")) return base;
    if (strstr(name, "8CapacityEv")) return capacity;
    if (strstr(name, "FindInt32")) return find_int;
    if (strstr(name, "SetInt32")) return set_int;
    if (strstr(name, "SetString")) return set_string;
    if (strstr(name, "7Decoder")) return abort;
    return NULL;
}
void nx2_on_stack(const u64 *a, u32 n, void (*fn)(const u64 *, u32), void *top) {
    assert(top && !n); fn(a,n);
}
#define BR_MOVIE_HOST_TEST 1
#include "switch1/direct_movie.inc"


static u32 packet(void *owner, int ts, u8 byte, u32 flags) {
    int i;
    Buffer b;
    assert(!movie_input_index(owner,&i,NULL));
    assert(!movie_input_buffer(owner,i,&b));
    assert(movie_send(owner,i,MV_INPUT_SIZE,1,ts,0)==MV_INVALID);
    assert(movie_send(owner,i,0,-1,ts,0)==MV_INVALID);
    ((u8 *)b.base)[7]=byte;
    return movie_send(owner,i,7,1,ts,flags);
}

static const char id[]="1234567890123456789012345678901234567890";
static void policy(void) {
    FILE *f=tmpfile();
    assert(f);
    fprintf(f,"[game] main: xyz, build %s); 0 system calls\n",id);
    fputs("[nx2] memory for graphics in this program's name: the title this was started over has 64 MB (19 in use)\n"
          "[movie] VP9 format=3 mode=2 methods=7ff software=0\n"
          "[player] video-out events=1 wakes=1 first=110\n"
          "[media] state=no-start\n",f);
    BrMovieHistory h;
    assert(!br_movie_history(f,id,&h));
    fputs("[ipc] test type 229 command -1: kernel 0, result fa66f, from compat2+1234\n",f);
    assert(br_movie_history(f,id,&h));
    assert(!br_movie_history(f,"0011223344556677889900112233445566778899",&h));
    assert(!br_movie_retry(64,320ull<<20,19ull<<20));
    assert(!br_movie_retry(64,64ull<<20,65ull<<20));
    fputs("[media] state=released\n",f);
    assert(!br_movie_history(f,id,&h));
    fputs("[movie] VP9 transfer texture delivered\n",f);
    assert(br_movie_history(f,id,&h));
    fputs("[movie] VP9 transfer failed at output\n",f);
    assert(!br_movie_history(f,id,&h));
    fclose(f);
}

int main(int argc, char **argv) {
    if (argc==4) {
        br_movie_build(argv[1]);
        br_movie_previous(argv[2]);
        assert(movie_prior==64);
        br_movie_previous(argv[3]);
        assert(!movie_prior);
        puts("PASS console log pair, only the failed host qualifies");
    }
    policy();
    br_pools.pages=3072;
    br_pools.storage=aligned_alloc(65536,br_pools.pages*65536);
    assert(br_pools.storage);
    br_pools.owners[3000]=7;
    assert(!br_video_borrow() && br_pools.pages==3072);
    br_pools.owners[3000]=0;
    assert(br_video_borrow() && !br_video_borrow());
    assert(!br_video_alloc(3,256) && !br_video_alloc(1,BR_VIDEO_RESERVE+1));
    br_video_return();
    assert(br_pools.pages==3072);
    u32 colors[4];
    const u8 y[]={16,235,16,235},uv[]={128,128};
    br_pack_texture(colors,y,2,uv,2,2,2,false);
    assert(colors[0]==0xff000000 && colors[1]==0xffffffff && colors[3]==colors[1]);
    const u8 super[]={0x84,0x82,0xc1,1,1,0xc1};
    assert(movie_visible(super,sizeof super)==1 && movie_visible(super,3)==-1);
    movie_prior=64;
    int a, b;
    for (int i = 0; i < 4; ++i) events[i] = &events[i];
    #define BIND(fn) br_movie_binding("_ZN5movie7Decoder" fn)
    assert(!br_movie_binding("_ZN5movie11DecoderImpl5StartEv") && !BIND("missing"));
    assert(BIND("C1ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi")==movie_constructor);
    vp9 = true;
    movie_constructor(&a,3,3,2,7);
    assert(!movie_slot(&a) && movie_start(&a)==42);
    movie_destroy(&a);
    assert(BIND("D1Ev") && BIND("9ConfigureEPNS_9MediaDataE") && BIND("20RegisterClientEventsEPNS_13DecoderEventsE"));
    assert(BIND("5StartEv") && BIND("4StopEv") && BIND("23AcquireInputBufferIndexEPiS1_"));
    assert(BIND("14GetInputBufferEiPNS_6BufferE") && BIND("24SendInputBufferForDecodeEiiilj"));
    assert(BIND("24AcquireOutputBufferIndexEPiPlPjS1_") && BIND("15GetOutputBufferEiPNS_6BufferE"));
    assert(BIND("24ReleaseOutputBufferIndexEi") && movie_api_ready());

    remote=320;
    movie_constructor(&a,3,3,2,7);
    assert(!movie_slot(&a) && movie_start(&a)==42);
    movie_destroy(&a);
    remote=64;
    for(int k=0;k<3;++k) {
        vp9=k!=0;
        movie_constructor(&a,k==1?5:3,k==2?4:3,k==2?1:2,7);
        assert(!movie_slot(&a) && movie_start(&a)==42);
        movie_destroy(&a);
    }
    Format f={.w=1920,.h=1080,.rate=30};
    movie_constructor(&a,3,3,2,7);
    assert(!movie_events(&a,events));
    fail_alloc=true;
    assert(movie_configure(&a,&f)==55 && restored==1 && !movie_slot(&a));
    movie_destroy(&a);
    fail_alloc=false;
    for(int k=0;k<4;++k) {
        movie_constructor(&a,3,3,2,7);
        movie_constructor(&b,5,1,1,7);
        assert(movie_slot(&a) && !movie_slot(&b));
        assert(!movie_events(&a,events) && !movie_configure(&a,&f) && !movie_start(&a));
        assert(!br_texture_submit(&texture,&dev,&client,y,2,uv,2,2,2));
        num=0;
        Buffer dst={&texture,8,0};
        get_rc=k==1 ? 0xfa66f:0;
        send_rc=k==2 ? 0xea01:0;
        if (k==1 || k==2) {
            assert(packet(&a,0,0x82,0)==MV_BAD_STATE && signals[num-1]==3);
            assert(movie_last_error(&a)==MV_BAD_STATE);
            assert(movie_output_index(&a,NULL,NULL,NULL,NULL)==MV_BAD_STATE);
        } else {
            assert(!packet(&a,0,0x84,0));
            assert(movie_output_index(&a,NULL,NULL,NULL,NULL)==MV_NO_OUTPUT);
            num=0;
            for (int i=0;i<4;i++) assert(!packet(&a,i*33333,0x82,i==3?MV_EOS:0));
            assert(signals[0]==2 && signals[1]==1 && movie_input_index(&a,NULL,NULL)==MV_NO_INPUT);
            for (int i=0;i<4;i++) {
                int slot;
                s64 time;
                u32 flags;
                assert(!movie_output_index(&a,&slot,&time,&flags,NULL) && !flags && time==i*33333);
                if (k==3) {
                    wait_rc=2;
                    assert(movie_output_buffer(&a,slot,&dst)==MV_BAD_STATE);
                    break;
                }
                Format out={0};
                assert(!movie_output_with_format(&a,slot,&dst,&out) && out.raw && out.h==1080 && out.w==1920);
                assert(released==(unsigned)i && movie_slot(&a)->frames[slot].state==MV_HELD);
                assert(!movie_release(&a,slot));
                assert(movie_release(&a,slot)==MV_INVALID);
            }
            if (!k) {
                u32 flags;
                int slot;
                assert(!movie_output_index(&a,&slot,NULL,&flags,NULL) && flags==MV_EOS);
                assert(!movie_output_buffer(&a,slot,&dst) && uploads==4 && released==4);
                assert(!movie_flush(&a) && !movie_stop(&a) && !movie_start(&a));
                assert(packet(&a,0,0xff,0)==MV_BAD_STATE && !movie_stop(&a));
            }
        }
        movie_destroy(&a); movie_destroy(&b);
        if(k!=3) assert(br_pools.pages==3072 && !br_loan.base);
    }
    assert(br_loan.fenced && br_pools.pages<3072 && !br_video_borrow());
    assert(ctor==dtor && submitted>0);
    free(br_pools.storage);
    puts("PASS native VP9 policy, transfer memory, texture queue, timestamps, EOS, SDK fallback, errors and GPU timeout");
}
