// SPDX-License-Identifier: GPL-2.0-only
// One native libounce decoder. Encoded samples go straight to the hardware.
// A displayed picture remains owned by the service until its GPU copy ends.
#pragma once
#include "direct_movie_policy.h"
#ifndef BR_MOVIE_HOST_TEST
#include <switch2/video/decoder.h>
#endif

enum {
    MV_VIDEO_OUTPUTS = 4, MV_INPUT_SIZE = 4 << 20,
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
} MovieRequest;

typedef struct {
    VideoFrame frame;
    s64 pts;
    u32 flags;
    enum { MV_FREE, MV_READY, MV_HELD } state;
} MovieFrame;

typedef struct {
    void *owner;
    void **events;
    VideoDecoder decoder;
    u8 *input;
    int width, height, rate, head, count, next;
    int ready[MV_VIDEO_OUTPUTS];
    bool opened, running, held, ended, reported, draining, delivered;
    u32 error;
    s64 timestamp;
    MovieFrame frames[MV_VIDEO_OUTPUTS];
} MovieDecoder;

bool br_video_borrow(void);
void *br_video_alloc(size_t alignment, size_t bytes);
void br_video_free(void *ptr);
void br_video_return(void);
bool br_texture_open(unsigned w, unsigned h);
void br_texture_close(void);
bool br_texture_submit(void *,void *,void *,const u8 *,unsigned,const u8 *,unsigned,unsigned,unsigned);

static MovieDecoder movie_decoder;
static MovieDecoder *movie_slot(void *owner) {
    return owner && __atomic_load_n(&movie_decoder.owner,__ATOMIC_ACQUIRE)==owner ? &movie_decoder : NULL;
}

static void movie_clear(MovieDecoder *d) {
    for (int i=0; i<MV_VIDEO_OUTPUTS; ++i) {
        MovieFrame *f = &d->frames[i];
        if (f->frame.width) videoDecoderReleaseFrame(&d->decoder,&f->frame);
        *f = (MovieFrame){0};
    }
    d->held = d->ended = d->draining = d->reported = false;
    d->error = d->head = d->count = d->next = 0;
}

static void movie_close(MovieDecoder *d) {
    movie_clear(d);
    if (d->opened) videoDecoderClose(&d->decoder);
    if (d->input) br_video_free(d->input);
    d->input = NULL;
    d->opened = d->running = false;
    br_video_return();
}

static int movie_free_frame(const MovieDecoder *d) {
    for (int i=0; i<MV_VIDEO_OUTPUTS; ++i) {
        int n=(d->next+i)%MV_VIDEO_OUTPUTS;
        if (d->frames[n].state==MV_FREE) return n;
    }
    return -1;
}

static bool movie_input_ready(const MovieDecoder *d) {
    return d->running && !d->error && !d->held && !d->draining && !d->ended && movie_free_frame(d)>=0;
}

static u32 movie_fail(MovieDecoder *d, MovieRequest *r, const char *why, u32 rc) {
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
    d->ready[(d->head+d->count++)%MV_VIDEO_OUTPUTS]=i;
    d->next=(i+1)%MV_VIDEO_OUTPUTS;
}

static void movie_update(MovieDecoder *d,MovieRequest *r) {
    if (d->draining && !d->ended) {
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
}

static u32 movie_process(MovieCommand command, void *owner, MovieRequest *r) {
    if (!owner) return MV_NATIVE;
    if (command==MV_ATTACH) {
        if (__atomic_load_n(&movie_decoder.owner,__ATOMIC_ACQUIRE)) return MV_NATIVE;
        movie_decoder.events=NULL;
        movie_decoder.delivered=false;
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
            ((d->width|d->height)&1) || !br_video_borrow()) return MV_INVALID;
        d->input=br_video_alloc(4096,MV_INPUT_SIZE);
        if (!d->input) return MV_BAD_STATE;
        const VideoDecoderConfig cfg={
            .codec=ViddecCodec_Vp9, .width=(u32)d->width, .height=(u32)d->height,
            .frame_rate=(u32)d->rate, .image_count=MV_VIDEO_OUTPUTS,
            .tiling=ViddecTilingMode_PitchLinear, .max_sample_size=MV_INPUT_SIZE
        };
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
        u32 rc=videoDecoderFlush(&d->decoder);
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
        const u8 *data=d->input+r->offset;
        int visible=movie_visible(data,r->bytes);
        if (visible<0) return movie_fail(d,r,"packet framing",MV_INVALID);
        if (r->bytes) {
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
            movie_enqueue(d,i,frame->timestamp_ns/1000,0);
        }
        d->draining=(r->flags&MV_EOS)!=0;
        movie_update(d,r);
        return 0;
    }
    case MV_TAKE_OUTPUT: {
        if (!d->running || !d->count) return d->error ? d->error : MV_NO_OUTPUT;
        r->index=d->ready[d->head];
        d->head=(d->head+1)%MV_VIDEO_OUTPUTS;
        r->count=--d->count;
        MovieFrame *f=&d->frames[r->index];
        f->state=MV_HELD;
        r->pts=f->pts;
        r->flags=f->flags;
        return 0;
    }
    case MV_GET_OUTPUT:
    case MV_RELEASE: {
        if (r->index<0 || r->index>=MV_VIDEO_OUTPUTS) return MV_INVALID;
        MovieFrame *f=&d->frames[r->index];
        if (f->state!=MV_HELD) return MV_INVALID;
        if (command==MV_GET_OUTPUT) {
            r->flags=f->flags;
            return 0;
        }
        if (f->frame.width) videoDecoderReleaseFrame(&d->decoder,&f->frame);
        *f=(MovieFrame){0};
        movie_update(d,r);
        return 0;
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
