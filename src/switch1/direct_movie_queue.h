// SPDX-License-Identifier: GPL-2.0-only
// One native libounce decoder. Encoded samples go straight to the hardware.
// A displayed picture remains owned by the service until its GPU copy ends.
#pragma once
#include "direct_movie_policy.h"
#include "direct_vp9.h"
#ifndef BR_MOVIE_HOST_TEST
#include <switch2/video/decoder.h>
#endif

enum {
    MV_VIDEO_OUTPUTS = 4, MV_MAX_OUTPUTS = BR_VP9_OUTPUTS, MV_COMPACT_IMAGES = 2, MV_INPUT_SIZE = 4 << 20,
    MV_INVALID = 0x100b, MV_BAD_STATE = 0x1000, MV_NO_INPUT = 0x1011,
    MV_NO_OUTPUT = 0x100e, MV_EOS = 4,
    MV_CODEC_VP9 = 3, MV_FORMAT_TEXTURE = 3, MV_MODE_TEXTURE = 2,
};
#define MV_NATIVE UINT32_MAX

typedef enum {
    MV_ATTACH, MV_DESTROY, MV_MANAGED, MV_CONFIGURE, MV_EVENTS, MV_START, MV_STOP,
    MV_FLUSH, MV_TAKE_INPUT, MV_GET_INPUT, MV_SEND, MV_TAKE_OUTPUT, MV_GET_OUTPUT,
    MV_RELEASE, MV_FORMAT, MV_ERROR, MV_GPU_ERROR,
} MovieCommand;

typedef struct {
    void **events, *data, *device, *sync;
    size_t bytes;
    int width, height, rate, index, offset, count;
    s64 pts;
    u32 flags, notify;
    bool compact,software;
} MovieRequest;

typedef struct {
    VideoFrame frame;
    BrVP9Picture planar;
    s64 pts;
    u32 flags;
    enum { MV_FREE, MV_READY, MV_HELD } state;
    unsigned cached; // 1-based RAM slot. Zero means a service-owned frame or EOS.
} MovieFrame;

typedef struct {
    void *owner;
    void **events;
    VideoDecoder decoder;
    u8 *input, *cache;
    int width, height, rate, head, count, next;
    int capacity, ready[MV_MAX_OUTPUTS];
    bool software, sw_pending, sw_finish, submitting;
    unsigned copied_mask;
    bool decoded, queued_full, released;
    bool opened, running, held, ended, reported, draining, delivered;
    u32 error;
    s64 timestamp;
    MovieFrame frames[MV_MAX_OUTPUTS];
} MovieDecoder;

bool br_video_borrow(unsigned width, unsigned height);
void *br_video_alloc(size_t alignment, size_t bytes);
void br_video_free(void *ptr);
void br_video_return(void);
bool br_texture_open(unsigned w, unsigned h);
void br_texture_close(void);
bool br_texture_planar(void *,void *,void *,const BrVP9Picture *,unsigned,unsigned);
bool br_texture_submit(void *,void *,void *,const u8 *,unsigned,const u8 *,unsigned,unsigned,unsigned);

static MovieDecoder movie_decoder;
static MovieDecoder *movie_slot(void *owner) {
    return owner && __atomic_load_n(&movie_decoder.owner,__ATOMIC_ACQUIRE)==owner ? &movie_decoder : NULL;
}

static void movie_drop(MovieDecoder *d, MovieFrame *f) {
    if (d->software && f->planar.plane[0]) br_sw_release((unsigned)(f-d->frames));
    else if (!f->cached && f->frame.width) videoDecoderReleaseFrame(&d->decoder,&f->frame);
    *f=(MovieFrame){0};
}

// Reserve cache space only after the real decoder and upload queue fit.
// Grow the number of logical outputs within the existing loan, never the
// number of graphics registrations. Failed allocations consume no space.
static bool movie_outputs(MovieDecoder *d,bool compact) {
    d->capacity=MV_VIDEO_OUTPUTS;
    if (!compact) return true;
    size_t bytes=(size_t)d->width*d->height*3/2;
    for (int n=MV_MAX_OUTPUTS; n>=MV_VIDEO_OUTPUTS; --n) {
        d->cache=br_video_alloc(4096,bytes*(n-MV_COMPACT_IMAGES));
        if (d->cache) {
            d->capacity=n;
            nx2_log("[movie] VP9 queue outputs=%u RAM cache=%u KiB\n",
                    (u64)n,(u64)(bytes*(n-MV_COMPACT_IMAGES))>>10);
            return true;
        }
    }
    return false;
}

// On a tight host only two
// surfaces need GPU registration. Move an older, fully decoded NV12 image
// to the render reserve only when both surfaces are still held. All access
// is serialized with texture upload and ReleaseOutputBufferIndex.
static bool movie_make_room(MovieDecoder *d) {
    if (!d->cache) return true;
    MovieFrame *move=NULL;
    unsigned owned=0, mask=0;
    for (int i=0; i<d->capacity; ++i) {
        MovieFrame *f=&d->frames[i];
        if (f->cached) mask |= 1u << (f->cached-1);
        else if (f->frame.width) { ++owned; move=f; }
    }
    if (owned<MV_COMPACT_IMAGES) return true;
    unsigned slot=0, slots=(unsigned)d->capacity-MV_COMPACT_IMAGES;
    while (slot<slots && (mask & (1u<<slot))) ++slot;
    if (slot==slots || !move) return false;
    const unsigned w=d->width, h=d->height;
    const size_t pixels=(size_t)w*h;
    u8 *dst=d->cache+slot*(pixels+pixels/2);
    VideoFrame image=move->frame;
    for (unsigned plane=0;plane<2;++plane) {
        const unsigned pitch=image.pitches[plane];
        if (!image.planes[plane] || pitch<w || pitch>16384) return false;
        u8 *base=dst+(plane?pixels:0);
        for (unsigned y=0;y<(h>>plane);++y)
            memcpy(base+y*w,image.planes[plane]+y*pitch,w);
        image.planes[plane]=base;
        image.pitches[plane]=w;
    }
    videoDecoderReleaseFrame(&d->decoder,&move->frame);
    move->cached=slot+1;
    move->frame=image;
    return true;
}

static void movie_clear(MovieDecoder *d) {
    for (int i=0; i<d->capacity; ++i) movie_drop(d,&d->frames[i]);
    d->copied_mask=0;
    d->sw_pending=d->sw_finish=false;
    d->held = d->ended = d->draining = d->reported = false;
    d->error = d->head = d->count = d->next = 0;
}

static void movie_close(MovieDecoder *d) {
    movie_clear(d);
    if (d->opened && d->software) br_sw_close();
    else if (d->opened) videoDecoderClose(&d->decoder);
    if (d->input) br_video_free(d->input);
    if (d->cache) br_video_free(d->cache);
    d->input = d->cache = NULL;
    d->capacity=0;
    d->decoded=d->queued_full=d->released=d->delivered=false;
    d->opened = d->running = false;
    br_video_return();
}

static int movie_free_frame(const MovieDecoder *d) {
    if (!d->capacity) return -1;
    for (int i=0; i<MV_VIDEO_OUTPUTS; ++i) {
        int n=(d->next+i)%MV_VIDEO_OUTPUTS;
        if (d->frames[n].state==MV_FREE) return n;
    }
    // Most readers only ever see the base indices. Use extra indices
    // exclusively when a reader has outstanding leases on all four.
    for (int i=MV_VIDEO_OUTPUTS; i<d->capacity; ++i)
        if (d->frames[i].state==MV_FREE) return i;
    return -1;
}

static bool movie_input_ready(const MovieDecoder *d) {
    return d->running && !d->error && !d->held && !d->submitting && !d->sw_pending && !d->draining && !d->ended && movie_free_frame(d)>=0;
}

static void movie_pool_report(void) {
    unsigned misses,starved;
    unsigned hits=br_sw_stats(&misses,&starved);
    nx2_log("[movie] VP9 scratch hits=%u misses=%u frame_exhausted=%u\n",
            (u64)hits,(u64)misses,(u64)starved);
}

static u32 movie_fail(MovieDecoder *d, MovieRequest *r, const char *why, u32 rc) {
    if (!d->error && d->software) movie_pool_report();
    if (!d->error) nx2_log("[movie] VP9 transfer failed at %s rc=%x\n",why,(u64)rc);
    d->error=MV_BAD_STATE;
    r->notify=8;
    return d->error;
}

// Read only VP9 packet framing. An invisible reference frame still has to be
// submitted but must not make the caller wait for a picture that never comes.
static int movie_visible(const u8 *p, size_t n) {
    if (!n) return 0;
    const unsigned marker=p[n-1];
    unsigned count=1, length_bytes=0;
    const u8 *sizes=NULL;
    if ((marker&0xe0)==0xc0) {
        count=1+(marker&7);
        length_bytes=1+((marker>>3)&3);
        size_t tail=2+count*length_bytes;
        if (tail>=n || p[n-tail]!=marker) return -1;
        n-=tail;
        sizes=p+n+1;
    }
    int visible=0;
    for (unsigned i=0;i<count;++i) {
        size_t len=sizes?0:n;
        for (unsigned k=0;k<length_bytes;++k) len|=(size_t)*sizes++<<(8*k);
        if (!len || len>n || (*p&0xf0)!=0x80) return -1;
        if (*p&0x0a) ++visible;
        n-=len;
        p+=len;
    }
    return n || visible>1 ? -1 : visible;
}

static void movie_enqueue(MovieDecoder *d,int i,s64 pts,u32 flags) {
    MovieFrame *f=&d->frames[i];
    f->pts=pts;
    f->flags=flags;
    f->state=MV_READY;
    d->ready[(d->head+d->count++)%d->capacity]=i;
    d->next=(i+1)%MV_VIDEO_OUTPUTS;
}

// Frame workers can deliver an earlier packet and retain the last few
// pictures. Drain those before EOS, including when all outputs are leased.
static u32 movie_update(MovieDecoder *d,MovieRequest *r) {
    while (d->software && d->sw_pending && !d->error) {
        int i=movie_free_frame(d);
        if (i<0) break;
        int64_t pts=0;
        int got=br_sw_receive((unsigned)i,&d->frames[i].planar,&pts);
        if (got<0) return movie_fail(d,r,"software picture",(u32)got);
        if (got) {
            movie_enqueue(d,i,pts,0);
            if (!d->decoded) nx2_log("[movie] VP9 first software frame decoded\n");
            d->decoded=true;
        } else if (d->draining && !d->sw_finish) {
            int rc=br_sw_decode(NULL,0,0);
            if (rc<0) return movie_fail(d,r,"software drain",(u32)rc);
            d->sw_finish=true;
        } else {
            d->sw_pending=false;
        }
    }
    if (d->draining && !d->sw_pending && !d->ended && !d->error) {
        int i=movie_free_frame(d);
        if (i>=0) {
            movie_enqueue(d,i,d->timestamp,MV_EOS);
            d->ended=true;
        }
    }
    r->notify=(unsigned)movie_input_ready(d) | (d->count ? 2u : 0u);
    if (!d->reported && d->count && !(d->frames[d->ready[d->head]].flags & MV_EOS)) {
        d->reported=true;
        r->notify|=4;
    }
    return 0;
}

static unsigned movie_available_threads(int w,int h) {
#ifdef BR_MOVIE_HOST_TEST
    (void)w; (void)h;
    return br_test_threads;
#else
    if (w<1280 && h<720) return 1;
    u64 cores=0;
    if (R_FAILED(svcGetInfo(&cores,InfoType_CoreMask,CUR_PROCESS_HANDLE,0))) return 1;
    unsigned n=__builtin_popcountll(cores);
    return n>=4 ? 3 : n>=2 ? 2 : 1;
#endif
}

static unsigned movie_threads(int w,int h) {
    unsigned n=movie_available_threads(w,h);
    return movie_thread_cap && movie_thread_cap<n ? movie_thread_cap : n;
}

static int movie_submit_packet(MovieDecoder *d,u8 *data,size_t size,s64 pts);
static u32 movie_process(MovieCommand command, void *owner, MovieRequest *r) {
    if (!owner) return MV_NATIVE;
    if (command==MV_ATTACH) {
        if (__atomic_load_n(&movie_decoder.owner,__ATOMIC_ACQUIRE)) return MV_NATIVE;
        movie_decoder.events=NULL;
        movie_decoder.delivered=false;
        movie_decoder.software=r && r->software;
        __atomic_store_n(&movie_decoder.owner,owner,__ATOMIC_RELEASE);
        return 0;
    }
    MovieDecoder *d=movie_slot(owner);
    if (!d) return MV_NATIVE;
    if (command==MV_MANAGED) return 0;
    if (command==MV_DESTROY) {
        movie_close(d);
        d->events=NULL;
        __atomic_store_n(&d->owner,NULL,__ATOMIC_RELEASE);
        return 0;
    }
    if (command==MV_EVENTS) {
        d->events=r->events;
        if (movie_input_ready(d)) r->notify=1;
        return 0;
    }
    if (command==MV_ERROR) return d->error;
    if (command==MV_CONFIGURE) {
        if (d->running) return MV_BAD_STATE;
        movie_close(d);
        d->width=r->width;
        d->height=r->height;
        d->rate=r->rate>0 && r->rate<=60 ? r->rate : 30;
        if (d->width<=0 || d->height<=0 || d->width>1920 || d->height>1080 ||
            ((d->width|d->height)&1) || !br_video_borrow(d->width,d->height)) return MV_INVALID;
        d->input=br_video_alloc(4096,MV_INPUT_SIZE+BR_VP9_PADDING);
        if (!d->input) return MV_BAD_STATE;
        if (d->software) {
            int error=br_sw_open(d->width,d->height,movie_threads(d->width,d->height));
            if (error) {
                nx2_log("[movie] VP9 failed at software open rc=%x\n",(u64)(u32)error);
                return MV_BAD_STATE;
            }
            if (movie_thread_cap) nx2_log("[movie] VP9 reduced workers=%u\n",(u64)movie_thread_cap);
            nx2_log("[movie] VP9 decoder threads=%u\n",(u64)br_sw_threads());
            d->opened=true;
            d->capacity=MV_MAX_OUTPUTS;
            return 0;
        }
        const VideoDecoderConfig cfg={
            .codec=ViddecCodec_Vp9, .width=(u32)d->width, .height=(u32)d->height,
            .frame_rate=(u32)d->rate, .image_count=r->compact ? MV_COMPACT_IMAGES : MV_VIDEO_OUTPUTS,
            .tiling=ViddecTilingMode_PitchLinear, .max_sample_size=MV_INPUT_SIZE
        };
        nx2_log("[movie] VP9 hardware setup %ux%u fps=%u images=%u\n",
                (u64)d->width,(u64)d->height,(u64)d->rate,(u64)cfg.image_count);
        u32 rc=videoDecoderCreate(&d->decoder,&cfg);
        if (rc) return rc;
        d->opened=true;
        return 0;
    }
    if (!d->opened) return MV_BAD_STATE;
    switch (command) {
    case MV_START:
        d->running=true;
        r->notify=movie_input_ready(d);
        return d->error;
    case MV_STOP:
    case MV_FLUSH: {
        if (command==MV_STOP) d->running=false;
        movie_clear(d);
        if (d->software) br_sw_flush();
        u32 rc=d->software ? 0 : videoDecoderFlush(&d->decoder);
        if (rc) return movie_fail(d,r,"flush",rc);
        r->notify=movie_input_ready(d);
        return 0;
    }
    case MV_TAKE_INPUT:
        if (!movie_input_ready(d)) return d->error ? d->error : MV_NO_INPUT;
        d->held=true;
        r->index=0;
        return 0;
    case MV_GET_INPUT:
        if (!d->held || r->index) return MV_INVALID;
        r->data=d->input;
        r->bytes=MV_INPUT_SIZE;
        return 0;
    case MV_SEND: {
        if (!d->held || r->index || r->offset<0 || r->offset>MV_INPUT_SIZE ||
            r->bytes>(size_t)(MV_INPUT_SIZE-r->offset) ||
            r->pts<INT64_MIN/1000 || r->pts>INT64_MAX/1000) return MV_INVALID;
        d->held=false;
        d->timestamp=r->pts;
        u8 *data=d->input+r->offset;
        if (d->software) {
            if (r->bytes) {
                int rc=movie_submit_packet(d,data,r->bytes,r->pts);
                if (rc<0) return movie_fail(d,r,"software packet",(u32)rc);
            }
            d->draining=(r->flags&MV_EOS)!=0;
            d->sw_pending=true;
            return movie_update(d,r);
        }
        int visible=movie_visible(data,r->bytes);
        if (visible<0) return movie_fail(d,r,"packet framing",MV_INVALID);
        if (r->bytes) {
            if (!movie_make_room(d)) return movie_fail(d,r,"output cache",MV_BAD_STATE);
            u32 rc=videoDecoderSubmit(&d->decoder,data,r->bytes,r->pts*1000,
                                      (r->flags&MV_EOS)!=0,100000000ull);
            if (rc) return movie_fail(d,r,"submit",rc);
        }
        if (visible) {
            int i=movie_free_frame(d);
            if (i<0) return movie_fail(d,r,"slot",MV_NO_OUTPUT);
            VideoFrame *frame=&d->frames[i].frame;
            u32 rc=videoDecoderGetFrame(&d->decoder,frame,250000000ull);
            if (rc) return movie_fail(d,r,"output",rc);
            if (frame->width!=(u32)d->width || frame->height!=(u32)d->height ||
                frame->timestamp_ns!=r->pts*1000 || frame->tiling!=ViddecTilingMode_PitchLinear ||
                !frame->planes[0] || !frame->planes[1]) return movie_fail(d,r,"frame metadata",MV_INVALID);
            if (!d->decoded) {
                d->decoded=true;
                nx2_log("[movie] VP9 first hardware frame ready\n");
            }
            movie_enqueue(d,i,frame->timestamp_ns/1000,0);
            if (!d->queued_full && movie_free_frame(d)<0) {
                d->queued_full=true;
                nx2_log("[movie] VP9 outputs busy ready=%u held=%u\n",
                        (u64)d->count,(u64)(d->capacity-d->count));
            }
        }
        d->draining=(r->flags&MV_EOS)!=0;
        return movie_update(d,r);
    }
    case MV_TAKE_OUTPUT: {
        if (!d->running || !d->count) return d->error ? d->error : MV_NO_OUTPUT;
        r->index=d->ready[d->head];
        d->head=(d->head+1)%d->capacity;
        r->count=--d->count;
        if (r->count) r->notify|=2; // Auto-reset events may coalesce several pictures.
        MovieFrame *f=&d->frames[r->index];
        d->copied_mask&=~(1u<<r->index);
        f->state=MV_HELD;
        r->pts=f->pts;
        r->flags=f->flags;
        return 0;
    }
    case MV_GET_OUTPUT:
    case MV_RELEASE: {
        if (r->index<0 || r->index>=d->capacity) return MV_INVALID;
        MovieFrame *f=&d->frames[r->index];
        if (d->software && command==MV_RELEASE && (d->copied_mask&(1u<<r->index))) return 0;
        if (f->state!=MV_HELD) return MV_INVALID;
        if (command==MV_GET_OUTPUT) {
            r->flags=f->flags;
            return 0;
        }
        if (!d->released && !(f->flags&MV_EOS)) {
            d->released=true;
            nx2_log("[movie] VP9 first picture released by player\n");
        }
        movie_drop(d,f);
        return movie_update(d,r);
    }
    case MV_GPU_ERROR:
        return movie_fail(d,r,"texture upload",MV_INVALID);
    case MV_FORMAT:
        r->width=d->width;
        r->height=d->height;
        r->rate=d->rate;
        return 0;
    default:
        return MV_BAD_STATE;
    }
}
