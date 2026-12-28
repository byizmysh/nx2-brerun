// SPDX-License-Identifier: GPL-2.0-only
// Real Direct adapter and texture queue, simulated hardware and NVN calls.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <pthread.h>
#include <sched.h>
#include <stdbool.h>


typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int64_t s64;
typedef struct { void *base; u64 capacity; int bytes; } Buffer;
typedef struct { int w, h, rate, stride, offset; bool raw; } Format;
static bool vp9=true, fail_alloc;
static int sdk_mode,sdk_fmt,sdk_releases,sdk_frames,sdk_case,sdk_tmp,sdk_info;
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
typedef struct { u32 width,height,tiling,slot; s64 timestamp_ns; const u8 *planes[2]; unsigned pitches[2]; } VideoFrame;
enum { ViddecCodec_Vp9=1, ViddecTilingMode_PitchLinear=1, BR_POOL_ALIGNMENT=65536 };
static u32 send_rc,get_rc,submitted,released;
static unsigned images, busy;
static s64 pts;
static u32 native_setup(void *obj,void *cfg) { assert(obj && cfg); return 55; }
static u32 native_events(void *obj,void **ev) { assert(obj && ev==events); ++restored; return 0; }
static struct { u32 lock; u8 *storage; unsigned pages; u64 owners[3072]; } br_pools;
static void nx2_spin_lock(u32 *lock) { assert(!*lock); *lock=1; }
static void nx2_spin_unlock(u32 *lock) { assert(*lock); *lock=0; }
static u64 armGetSystemTick(void) { static u64 ticks; return __atomic_add_fetch(&ticks,1000,__ATOMIC_RELAXED); }
static u64 armTicksToNs(u64 ticks) { return ticks; }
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
static int test_w=1920,test_h=1080;
static int width(const void *o) {assert(o==&texture);return test_w;}
static int height(const void *o) {assert(o==&texture);return test_h;}
static int get_fmt(const void *o) {assert(o==&texture);return format;}
static u64 finish(void *o) {assert(o);return 54321;}
static void copy(void *o,u64 a,void *tex,const void *view,const int *box,int flags) {
    assert(o && a==0x800000+BR_VIDEO_COMMAND && tex==&texture && !view && !flags);
    assert(box[3]==test_w && box[4]==test_h && box[5]==1);
    ++uploads;
}
static void submit(void *q,int count,const u64 *items) {assert(q && count==1 && items[0]==54321);}
static void fence(void *q,void *sync,int mode,int flags) {assert(q && sync && !mode && !flags);}
static pthread_barrier_t overlap_barrier;
static bool check_overlap;
static int wait_gpu(const void *s,u64 ns) {
    assert(s && ns && ns<=250000000);
    if (check_overlap) pthread_barrier_wait(&overlap_barrier);
    return wait_rc;
}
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
    assert(cfg->codec==1 && cfg->image_count==(remote==128?4u:2u) && cfg->width==1920 && cfg->height==1080);
    assert(!busy);
    images=cfg->image_count;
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
    static u8 y[4][2048*1080], uv[4][2048*540];
    assert(d && timeout && timeout<=250000000);
    if (get_rc) return get_rc;
    unsigned i=0;
    while (i<images && (busy&(1u<<i))) ++i;
    assert(i<images);
    busy|=1u<<i;
    y[i][1079*2048+1919]=(u8)(pts/1000/33333+11);
    uv[i][539*2048+1919]=(u8)(pts/1000/33333+21);
    *f=(VideoFrame){.width=1920,.height=1080,.timestamp_ns=pts,.tiling=1,.planes={y[i],uv[i]},.pitches={2048,2048},.slot=i};
    return 0;
}
static void videoDecoderReleaseFrame(VideoDecoder *d,VideoFrame *f) {
    assert(d && f->width && f->pitches[0]==2048 && (busy&(1u<<f->slot)));
    busy &= ~(1u<<f->slot);
    ++released; *f=(VideoFrame){0};
}
static int videoDecoderFlush(VideoDecoder *d) {assert(d);return 0;}
static void videoDecoderClose(VideoDecoder *d) {br_video_free(d->mem);d->mem=NULL;}
static void *nx2_through_host(void *p) { return p; }
static int br_player_vp9(void) { return vp9; }
static void movie_take(u32 *lock) {
    while (__atomic_exchange_n(lock,1,__ATOMIC_ACQUIRE)) sched_yield();
}
static void movie_give(u32 *lock) { assert(__atomic_exchange_n(lock,0,__ATOMIC_RELEASE)); }
static void signal_event(void *ev) {
    int index = (void **)ev - events;
    assert(index >= 0 && index < 4 && num < 256);
    signals[num++] = index;
}
static void construct(void *obj, int type, int fmt, int mode, int priority) {
    assert(obj && type && fmt && mode && priority == 7); ++ctor; sdk_mode=mode; sdk_fmt=fmt;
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
    if (!strcmp(key,"nv12-uv-offset")) { *out=f->offset; return f->offset!=0; }
    if (!strcmp(key,"nv12-uv-stride") || !strcmp(key,"nv12-y-stride")) { *out=f->stride; return f->stride!=0; }
    if (strcmp(key,"width") && strcmp(key,"height") && strcmp(key,"frame-rate")) return 0;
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
static void sdk_buffer(void *p,void *data,u64 n) {
    assert(!sdk_tmp && n>=2048*1080*3/2+64); ++sdk_tmp; set_data(p,data,n);
}
static void sdk_destroy_buffer(void *p) { assert(p && sdk_tmp==1); --sdk_tmp; }
static void sdk_format(void *p) { assert(!sdk_info); ++sdk_info; memset(p,0,sizeof(Format)); }
static void sdk_destroy_format(void *p) { assert(p && sdk_info==1); --sdk_info; }
static int sdk_size(void *b) { return ((Buffer *)b)->bytes; }
static int sdk_offset(void *b) { assert(b); return 64; }
static u32 sdk_release(void *self,int i) { assert(self && i==3); ++sdk_releases; return 0; }
static u32 sdk_index(void *self,int *index,s64 *t,u32 *flags,int *left) {
    assert(self && index); *index=3;
    if (left) *left=0;
    if (t) *t=4096;
    if (flags) *flags=sdk_case==1?4:0;
    return 0;
}
static u32 sdk_copy(void *self,int i,void *buffer,void *format) {
    assert(self && i==3 && sdk_tmp==1 && format);
    Buffer *buf=buffer;
    Format *meta=format;
    assert(buf->base && buf->base!=&texture);
    meta->stride=2048;
    meta->offset=2048*1080;
    buf->bytes=2048*1080*3/2;
    if (sdk_case==1) { buf->bytes=0; return 0; }
    if (sdk_case==2) meta->offset=INT32_MAX;
    if (sdk_case==3) buf->bytes=256;
    if (sdk_case==4) return 0x100b;
    memset((u8*)buf->base+64,16,2048*1080);
    memset((u8*)buf->base+64+2048*1080,128,2048*540);
    ++sdk_frames;
    return 0;
}
static u32 sdk_configure(void *self,void *format) { assert(self && format && sdk_mode==1);return 0; }
static void *nx2_symbol(const char *name) {
    if (strstr(name,"BufferC1EPvm")) return sdk_case==5? NULL:sdk_buffer;
    if (strstr(name,"BufferD1Ev")) return sdk_destroy_buffer;
    if (strstr(name,"MediaDataC1Ev")) return sdk_format;
    if (strstr(name,"MediaDataD1Ev")) return sdk_destroy_format;
    if (strstr(name,"Buffer4SizeEv")) return sdk_size;
    if (strstr(name,"Buffer6OffsetEv")) return sdk_offset;
    if (strstr(name,"ReleaseOutputBufferIndex")) return sdk_release;
    if (strstr(name,"AcquireOutputBufferIndex")) return sdk_index;
    if (strstr(name,"GetOutputBufferEiPNS_6BufferEPNS")) return sdk_copy;
    if (strstr(name,"Configure") && sdk_mode==1) return sdk_configure;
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
static unsigned br_test_threads=3;
static int send_test(u8 *data,size_t length,int64_t pts) {
    if (check_overlap && length) pthread_barrier_wait(&overlap_barrier);
    return br_sw_decode(data,length,pts);
}
#define br_sw_decode send_test
#include "switch1/direct_movie.inc"
#undef br_sw_decode
typedef struct { void *owner; int index,size; s64 pts; } TestSubmission;
static void *test_producer(void *arg) {
    TestSubmission *s=arg;
    assert(!movie_send(s->owner,s->index,0,s->size,s->pts,0));
    return NULL;
}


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
    assert(!br_movie_history(f,id,&h) && !h.software);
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
    for (int k=0;k<9;k++) {
        f=tmpfile(); assert(f);
        fprintf(f,"[game] main: x, build %s)\n[movie] host=1234\n"
                  "[nx2] memory for graphics started over has 64 MB\n"
                  "[movie] VP9 format=3 mode=2 methods=7ff transfer=1\n",id);
        if (k<5) {
            if (k!=1) fputs("[movie] VP9 SDK RAM selected\n",f);
            if (k!=2) fputs("[movie] VP9 SDK output FA66F\n",f);
            fputs("[media] state=no-start\n[player] video-out wakes=1 first=91\n",f);
            if (k==3) fputs("[media] state=read-error\n",f);
            if (k==4) fputs("[media] state=released\n",f);
        } else {
            fputs("[movie] VP9 software retry after hardware FA66F\n",f);
            if (k!=6) fputs("[movie] VP9 first software frame decoded\n",f);
            fputs("[movie] VP9 transfer texture delivered\n",f);
            if (k!=7) fputs("[media] state=released\n",f);
            if (k==8) fputs("[movie] VP9 transfer failed at texture upload\n",f);
        }
        br_movie_history(f,id,&h);
        assert(h.software==(k==0 || k==5));
        fclose(f);
    }
    for (int k=0;k<5;++k) {
        f=tmpfile(); assert(f);
        fprintf(f,"[game] main: x, build %s)\n"
                  "[nx2] memory for graphics started over has 64 MB\n"
                  "[movie] VP9 format=3 mode=2 methods=7ff transfer=1\n",id);
        if (k!=1) fputs("[movie] VP9 setup gsvInitialize rc=200f3\n",f);
        fputs("[movie] VP9 transfer failed at setup rc=200f3, restoring SDK\n"
              "[player] video-out wakes=1 first=96\n[media] state=no-start\n",f);
        if (k!=2) fputs("[movie] VP9 SDK output FA66F\n",f);
        if (k==3) fputs("[media] state=read-error\n",f);
        if (k==4) fputs("[movie] VP9 SDK RAM selected\n",f);
        assert(br_movie_history(f,id,&h)==(k==0 || k==4));
        assert(!h.software); // No identified host, never use the CPU.
        fclose(f);
    }
    for (int k=0;k<7;++k) {
        f=tmpfile();
        assert(f);
        fprintf(f,"[game] main: x, build %s)\n"
                  "[nx2] memory for graphics started over has 64 MB\n"
                  "[movie] VP9 format=3 mode=2 methods=7ff transfer=0 skip=1 previous=%d MiB\n",
                  id,k==2 ? 128 : 64);
        if (k!=3) fputs(k==1 ? "[movie] VP9 startup EOS delivered\n" :
                               "[movie] VP9 startup first index acquired\n",f);
        fputs("[media] state=no-start\n",f);
        if (k!=4) fputs("[media] state=no-start\n",f);
        if (k==5) fputs("[media] state=read-error\n",f);
        if (k==6) fputs("[media] state=released\n",f);
        assert(br_movie_history(f,id,&h)==(k<=1) && !h.software);
        fclose(f);
    }
}

static u32 read_le(const u8 *p) {
    return p[0] | ((u32)p[1]<<8) | ((u32)p[2]<<16) | ((u32)p[3]<<24);
}
void *br_vp9_mallocz(size_t);
void *br_vp9_malloc_array(size_t,size_t);
void br_vp9_freep(void *);

static void test_workspace(unsigned workers) {
    unsigned misses,empty;
    void *a[3],*b[3];
    const size_t size=test_w<=1280 && test_h<=720?3041280:6462720;
    for (unsigned round=1;round<=2;round++) {
        for (unsigned i=0;i<workers;i++) {
            a[i]=br_vp9_mallocz(size);
            b[i]=br_vp9_malloc_array(size==3041280?14400:32400,68);
            assert(a[i] && b[i] && !((u8 *)a[i])[size-1]);
            memset(a[i],1,size);
        }
        assert(br_sw_stats(&misses,&empty)==round*workers*2 && misses==round-1 && !empty);
        {
            void *extra=br_vp9_mallocz(size);
            assert(extra && !br_vp9_malloc_array(SIZE_MAX,2));
            br_vp9_freep(&extra);
            assert(!extra);
        }
        for (unsigned i=0;i<workers;i++) {
            br_vp9_freep(&a[i]); br_vp9_freep(&b[i]);
            assert(!a[i] && !b[i]);
        }
        assert(br_sw_stats(&misses,&empty)==round*workers*2 && misses==round && !empty);
    }
}

static void decode_clip(void *owner,const char *path,const char *expected) {
    FILE *ivf=fopen(path,"rb"),*raw=fopen(expected,"rb");
    u8 header[32];
    assert(ivf && raw && fread(header,1,32,ivf)==32 && !memcmp(header,"DKIF",4));
    assert(!memcmp(header+8,"VP90",4));
    test_w=read_le(header+12)&65535;
    test_h=read_le(header+12)>>16;
    Format f={.w=test_w,.h=test_h,.rate=30};
    const size_t bytes=(size_t)test_w*test_h*3/2;
    u8 *reference=malloc(bytes);
    assert(reference);
    movie_constructor(owner,3,3,2,7);
    assert(movie_slot(owner) && movie_slot(owner)->software && !movie_ram_owner(owner));
    assert(!movie_configure(owner,&f) && !movie_start(owner));
    unsigned active=br_sw_threads();
    assert(active==movie_threads(test_w,test_h));
    if (active>1 && !getenv("BR_TEST_WORKSPACE")) test_workspace(active);
    int n=0,packets=0;
    bool draining=false;
    while (true) {
        int i;
        if (!draining) {
            if (fread(header,1,12,ivf)==12) {
                unsigned size=read_le(header);
                Buffer b={0};
                assert(size>0 && size<=MV_INPUT_SIZE && !movie_input_index(owner,&i,NULL));
                assert(!movie_input_buffer(owner,i,&b) && fread(b.base,1,size,ivf)==size);
                assert(!movie_send(owner,i,0,size,(s64)packets++*33333,0));
            } else {
                if (getenv("BR_TEST_WORKSPACE")) {
        unsigned misses,empty,hits=br_sw_stats(&misses,&empty);
        printf("workspace hits=%u misses=%u exhausted=%u\n",hits,misses,empty);
        assert(hits && !misses && !empty);
    }
    assert(feof(ivf) && !movie_input_index(owner,&i,NULL));
                assert(!movie_send(owner,i,0,0,0,MV_EOS));
                draining=true;
            }
        }
        s64 pts=-1; u32 flags=0;
        u32 rc=movie_output_index(owner,&i,&pts,&flags,NULL);
        if (rc==MV_NO_OUTPUT && !draining) continue;
        assert(!rc);
        if (flags==MV_EOS) {
            assert(draining && !movie_release(owner,i));
            break;
        }
        assert(!flags && pts==(s64)n*33333);
        const BrVP9Picture *pic=&movie_slot(owner)->frames[i].planar;
        assert(fread(reference,1,bytes,raw)==bytes);
        for (int j=0;j<test_h;j++)
            assert(!memcmp(reference+j*test_w,pic->plane[0]+j*pic->pitch[0],test_w));
        for (int j=0;j<test_h/2;j++) for (int k=0;k<test_w/2;k++) {
            const u8 *pair=reference+(test_h+j)*test_w+2*k;
            assert(pair[0]==pic->plane[1][j*pic->pitch[1]+k] && pair[1]==pic->plane[2][j*pic->pitch[2]+k]);
        }
        format=(n&1)?0x99:0x25;
        u32 *expected=malloc((size_t)test_w*test_h*4);
        assert(expected);
        br_pack_texture(expected,reference,test_w,reference+test_w*test_h,test_w,test_w,test_h,n&1);
        Buffer dst={&texture,8,0};
        assert(!movie_output_buffer(owner,i,&dst));
        assert(!memcmp(expected,(u8 *)br_upload.storage+BR_VIDEO_COMMAND,(size_t)test_w*test_h*4));
        free(expected);
        assert(movie_slot(owner)->frames[i].state==MV_FREE);
        if (n%2==0) assert(!movie_release(owner,i));
        ++n;
    }
    assert(feof(ivf) && fgetc(raw)==EOF && n>=10 && uploads==n);
    int i; u32 flags=0;
    assert(movie_output_index(owner,&i,NULL,&flags,NULL)==MV_NO_OUTPUT);
    // Hold all eight decoded frames. Earlier planes must survive later
    // decodes, a full queue must apply backpressure, flush must free all.
    for (int round=0;round<2;round++) {
        assert(!movie_flush(owner) && !fseek(ivf,32,SEEK_SET));
        rewind(raw);
        int held[BR_VP9_OUTPUTS],count=0,sent=0;
        while (count<BR_VP9_OUTPUTS) {
            assert(fread(header,1,12,ivf)==12);
            unsigned size=read_le(header);
            Buffer input={0};
            assert(size<=MV_INPUT_SIZE && !movie_input_index(owner,&i,NULL));
            assert(!movie_input_buffer(owner,i,&input) && fread(input.base,1,size,ivf)==size);
            assert(!movie_send(owner,i,0,size,sent++*33333,0));
            s64 ts;
            u32 rc=movie_output_index(owner,&i,&ts,&flags,NULL);
            if (rc==MV_NO_OUTPUT) continue;
            assert(!rc && ts==count*33333);
            held[count++]=i;
        }
        assert(movie_input_index(owner,&i,NULL)==MV_NO_INPUT);
        for (int j=0;j<count;j++) {
            const BrVP9Picture *pic=&movie_slot(owner)->frames[held[j]].planar;
            assert(fread(reference,1,bytes,raw)==bytes);
            for (int row=0;row<test_h;row++)
                assert(!memcmp(reference+row*test_w,pic->plane[0]+row*pic->pitch[0],test_w));
        }
        if (!round) while (count) assert(!movie_release(owner,held[--count]));
    }
    // Require a real input submission while a previous upload is blocked.
    // Either side holding the shared lock across the barrier would deadlock.
    assert(!movie_flush(owner) && !fseek(ivf,32,SEEK_SET));
    int index=-1;
    for (int k=0;k<8;k++) {
        Buffer b={0};
        assert(fread(header,1,12,ivf)==12);
        unsigned size=read_le(header);
        assert(size<=MV_INPUT_SIZE && !movie_input_index(owner,&i,NULL));
        assert(!movie_input_buffer(owner,i,&b) && fread(b.base,1,size,ivf)==size);
        if (index>=0) {
            assert(!pthread_barrier_init(&overlap_barrier,NULL,2));
            check_overlap=true;
            TestSubmission s={owner,i,(int)size,k*33333};
            pthread_t producer;
            assert(!pthread_create(&producer,NULL,test_producer,&s));
            Buffer out={&texture,8,0};
            assert(!movie_output_buffer(owner,index,&out));
            assert(!pthread_join(producer,NULL));
            check_overlap=false;
            assert(!pthread_barrier_destroy(&overlap_barrier));
            break;
        }
        assert(!movie_send(owner,i,0,size,k*33333,0));
        s64 t;
        if (movie_output_index(owner,&index,&t,&flags,NULL)) index=-1;
    }
    assert(movie_stats.overlaps && !movie_flush(owner) && !movie_stop(owner));
    movie_destroy(owner);
    assert(!br_loan.base && !busy && !submitted && !images);
    printf("PASS software VP9 %dx%d (%u threads): %d frames match, timestamps, upload, copy-release and EOS\n",test_w,test_h,active,n);
    fclose(raw);fclose(ivf);free(reference);
}

int main(int argc, char **argv) {
    if (getenv("BR_TEST_THREADS")) br_test_threads=atoi(getenv("BR_TEST_THREADS"));
    movie_host_id=getenv("BR_TEST_HOST") ? strtoull(getenv("BR_TEST_HOST"),NULL,16) : 0x1234;
    if (argc==7) {
        br_movie_build(argv[1]);
        br_movie_previous(argv[2]);
        assert(movie_software && movie_thread_cap==2);
        br_movie_previous(argv[3]);
        assert(!movie_software && movie_prior==64 && !movie_thread_cap);
        br_movie_older(argv[2]);
        assert(movie_software && movie_thread_cap==2);
        br_movie_previous(argv[4]);
        assert(!movie_prior && !movie_software);
        br_movie_previous(argv[5]);
        assert(!movie_prior && !movie_software);
        br_movie_previous(argv[6]);
        assert(movie_software && movie_thread_cap==2);
        movie_host_id++;
        br_movie_previous(argv[3]); br_movie_older(argv[2]);
        assert(!movie_prior && !movie_software && !movie_thread_cap);
        puts("PASS VP9 ENOMEM step-down, retry preservation, single-worker stop and host isolation");
        return 0;
    }
    if (argc==4) {
        br_movie_build(argv[1]);
        br_movie_previous(argv[2]);
        assert(movie_prior==64);
        br_movie_previous(argv[3]);
        assert(!movie_prior);
        assert(movie_lookback==64);
        br_movie_older(argv[2]);
        assert(movie_prior==64);
        remote=128;
        br_movie_previous(argv[3]); br_movie_older(argv[2]);
        assert(!movie_prior);
        remote=64;
        puts("PASS console log pair and return from a larger host");
    }
    policy();
    movie_software=false;
    br_pools.pages=3072;
    br_pools.storage=aligned_alloc(65536,br_pools.pages*65536);
    assert(br_pools.storage);
    br_pools.owners[3000]=7;
    assert(!br_video_borrow(1920,1080) && br_pools.pages==3072);
    br_pools.owners[3000]=0;
    br_pools.owners[1600]=7;
    assert(!br_video_borrow(1920,1080));
    assert(br_video_borrow(1280,720) && br_pools.pages==1792);
    assert(!br_video_alloc(1,(80u<<20)+1));
    br_video_return();
    assert(br_pools.pages==3072 && br_pools.owners[1600]==7);
    br_pools.owners[1600]=0;
    assert(br_video_borrow(1920,1080) && !br_video_borrow(1920,1080));
    assert(!br_video_alloc(3,256) && !br_video_alloc(1,BR_VIDEO_RESERVE+1));
    br_video_return();
    assert(br_pools.pages==3072);
    u32 colors[4];
    const u8 y[]={16,235,16,235},uv[]={128,128};
    br_pack_texture(colors,y,2,uv,2,2,2,false);
    assert(colors[0]==0xff000000 && colors[1]==0xffffffff && colors[3]==colors[1]);
    const u8 super[]={0x84,0x82,0xc1,1,1,0xc1};
    assert(movie_visible(super,sizeof super)==1 && movie_visible(super,3)==-1);
    // Constrain the unused tail to different sizes after decoder setup.
    for (int room=1;room<=6;room++) {
        MovieDecoder mock={.width=1920,.height=1080};
        assert(br_video_borrow(1920,1080));
        br_loan.capacity=(size_t)room*1920*1080*3/2;
        assert(movie_outputs(&mock,true)==(room>=2));
        if (room>=2) {
            assert(mock.capacity==room+2 && br_loan.cursor==br_loan.capacity);
            br_video_free(mock.cache);
        } else assert(!br_loan.cursor && !mock.cache);
        br_video_return();
    }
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

    if (argc==5) {
        br_movie_build(argv[1]);
        br_movie_previous(argv[2]);
        assert(movie_prior==64 && !movie_software);
        br_movie_previous(argv[3]);
        assert(!movie_prior && !movie_software);
        movie_host_id=0;
        br_movie_previous(argv[4]);
        assert(!movie_prior && !movie_software);
        free(br_pools.storage);
        puts("PASS native first, hardware retry before software, unknown host stays native");
        return 0;
    }
    if (argc==3) {
        br_movie_build(argv[1]);
        movie_host_id=0x1234;
        br_movie_previous(argv[2]);
        assert(movie_software && movie_prior==64);
        movie_host_id=0x5678;
        br_movie_previous(argv[2]);
        assert(!movie_software && !movie_prior);
        free(br_pools.storage);
        puts("PASS different host on equal graphics budget keeps the SDK");
        return 0;
    }
    if (argc==6) {
        br_movie_build(argv[1]);
        br_movie_previous(argv[3]);
        assert(!movie_software);
        br_movie_previous(argv[2]);
        assert(movie_software && movie_prior==64);
        decode_clip(&a,argv[4],argv[5]);
        free(br_pools.storage);
        return 0;
    }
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
    for (sdk_case=0; sdk_case<=5; ++sdk_case) {
        movie_constructor(&a,3,3,2,7);
        assert(!movie_slot(&a) && !busy && !submitted && !images);
        if (sdk_case==5) {
            assert(!movie_ram_owner(&a) && sdk_fmt==3 && sdk_mode==2);
            movie_destroy(&a);
            break;
        }
        assert(movie_ram_owner(&a) && sdk_fmt==4 && sdk_mode==1 && br_loan.capacity==(24u<<20));
        assert(!movie_configure(&a,&f));
        int slot=-1,left=-1;
        s64 time=-1;
        u32 flag=0;
        Buffer destination={&texture,8,0};
        int before=sdk_releases, sent=uploads;
        assert(!movie_output_index(&a,&slot,&time,&flag,&left));
        assert(slot==3 && time==4096 && left==0 && flag==(sdk_case==1?4u:0u));
        assert(movie_output_size(&a,NULL,NULL)==0x1006);
        assert(movie_output_copy(&a,slot,&texture,NULL)==MV_INVALID);
        assert(!movie_output_buffer(&a,slot,&destination)==(sdk_case<2));
        assert(destination.base==&texture && destination.capacity==8);
        assert(uploads==sent+(sdk_case==0) && !sdk_tmp && !sdk_info);
        assert(!movie_release(&a,slot) && sdk_releases==before+1);
        if (!sdk_case) {
            Format info={0};
            assert(!movie_output_index(&a,&slot,NULL,NULL,NULL));
            assert(!movie_output_with_format(&a,slot,&destination,&info));
            assert(info.stride==2048 && sdk_releases==before+2 && uploads==sent+2);
            assert(!movie_release(&a,slot) && sdk_releases==before+2);
        }
        movie_destroy(&a);
        assert(!br_loan.base && !movie_ram_owner(&a) && !sdk_tmp && !sdk_info && br_pools.pages==3072);
    }
    sdk_case=0; uploads=0;
    puts("PASS SDK NV12 retry: texture, padded pitch/offset, EOS, release, missing API, bounds and copy errors");
    remote=movie_prior=80;
    movie_constructor(&a,3,3,2,7);
    assert(!movie_events(&a,events));
    fail_alloc=true;
    assert(movie_configure(&a,&f)==55 && restored==1 && !movie_slot(&a));
    movie_destroy(&a);
    fail_alloc=false;
    remote=movie_prior=128;
    movie_constructor(&a,3,3,2,7);
    assert(!movie_configure(&a,&f) && images==4 && !movie_slot(&a)->cache && !movie_start(&a));
    for (int i=0;i<4;++i) assert(!packet(&a,i*33333,0x82,0));
    assert(busy==15 && !released && !movie_flush(&a) && !busy && released==4);
    movie_destroy(&a);
    remote=movie_prior=80; released=0;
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
            assert(images==2 && busy==3 && movie_slot(&a)->cache);
            assert(signals[0]==2 && signals[1]==1 && movie_input_index(&a,NULL,NULL)==MV_NO_INPUT);
            for (int i=0;i<4;i++) {
                int slot;
                s64 time;
                u32 flags;
                assert(!movie_output_index(&a,&slot,&time,&flags,NULL) && !flags && time==i*33333);
                const VideoFrame *pic=&movie_slot(&a)->frames[slot].frame;
                assert(pic->planes[0][1079*pic->pitches[0]+1919]==i+11);
                assert(pic->planes[1][539*pic->pitches[1]+1919]==i+21);
                if (k==3) {
                    wait_rc=2;
                    assert(movie_output_buffer(&a,slot,&dst)==MV_BAD_STATE);
                    break;
                }
                Format out={0};
                assert(!movie_output_with_format(&a,slot,&dst,&out) && out.raw && out.h==1080 && out.w==1920);
                assert(movie_slot(&a)->frames[slot].state==MV_HELD);
                unsigned before=released;
                bool cached=movie_slot(&a)->frames[slot].cached!=0;
                assert(!movie_release(&a,slot) && released==before+!cached);
                assert(movie_release(&a,slot)==MV_INVALID);
            }
            if (!k) {
                u32 flags;
                int slot;
                assert(!movie_output_index(&a,&slot,NULL,&flags,NULL) && flags==MV_EOS);
                assert(!movie_output_buffer(&a,slot,&dst) && uploads==4 && released==4);
                assert(!movie_flush(&a) && !movie_stop(&a) && !movie_start(&a));
                // Hold every picture at once, including both service
                // images. Re-read in reverse to detect early slot reuse.
                assert(movie_slot(&a)->capacity==8);
                int leases[8];
                for (int round=0;round<2;round++) {
                    num=0;
                    for (int i=0;i<8;i++) assert(!packet(&a,i*33333,0x82,0));
                    assert(movie_input_index(&a,NULL,NULL)==MV_NO_INPUT && busy==3);
                    for (int i=0;i<8;i++) {
                        int left=-1, prev=num;
                        s64 t=-1;
                        assert(!movie_output_index(&a,&leases[i],&t,NULL,&left));
                        assert(left==7-i && t==i*33333 && leases[i]>=0 && leases[i]<8);
                        if (left) assert(num==prev+1 && signals[prev]==1);
                    }
                    assert(movie_input_index(&a,NULL,NULL)==MV_NO_INPUT);
                    assert(movie_release(&a,8)==MV_INVALID && movie_release(&a,-1)==MV_INVALID);
                    for (int i=7;i>=0;i--) {
                        const VideoFrame *v=&movie_slot(&a)->frames[leases[i]].frame;
                        assert(v->planes[0][1079*v->pitches[0]+1919]==i+11);
                        assert(v->planes[1][539*v->pitches[1]+1919]==i+21);
                        assert(!movie_release(&a,leases[i]));
                    }
                    assert(!busy);
                }
                assert(!movie_flush(&a));
                assert(packet(&a,0,0xff,0)==MV_BAD_STATE && !movie_stop(&a));
            }
        }
        movie_destroy(&a); movie_destroy(&b);
        assert(!busy);
        if(k!=3) assert(br_pools.pages==3072 && !br_loan.base);
    }
    assert(br_loan.fenced && br_pools.pages<3072 && !br_video_borrow(1920,1080));
    assert(ctor==dtor && submitted>0);
    free(br_pools.storage);
    puts("PASS native VP9 policy, transfer memory, texture queue, timestamps, EOS, SDK fallback, errors and GPU timeout");
}
