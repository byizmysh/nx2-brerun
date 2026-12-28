// SPDX-License-Identifier: GPL-2.0-only
// The same software-only decoder as BreRun's original player. The game runtime
// is a separate executable. Keep its codec list and allocations local to it.
#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>
#include <libavutil/mem.h>
#include <libavutil/buffer.h>
#include <errno.h>
#include <stdint.h>
#include <string.h>

#ifdef __SWITCH2__
#include "nx2.h"
// Switch portlibs libavcodec 61 exports the VP9 descriptor from the static
// archive. FFCodec starts with its public AVCodec. Do not link allcodecs.o
// (all encoders/decoders together exceed the embedded engine's size limit).
#if LIBAVCODEC_VERSION_MAJOR != 61
#error Recheck the static VP9 descriptor before changing the Switch FFmpeg ABI
#endif
extern const AVCodec ff_vp9_decoder;
const AVCodec *__wrap_avcodec_find_decoder(enum AVCodecID id) {
    if (id != AV_CODEC_ID_VP9 || ff_vp9_decoder.id != id ||
        ff_vp9_decoder.type != AVMEDIA_TYPE_VIDEO || strcmp(ff_vp9_decoder.name, "vp9")) return NULL;
    return &ff_vp9_decoder;
}
const AVCodec *__wrap_avcodec_find_encoder(enum AVCodecID id) {
    (void)id;
    return NULL;
}
const AVCodec *__wrap_av_codec_iterate(void **cursor) {
    if (*cursor) return NULL;
    *cursor = (void *)&ff_vp9_decoder;
    return __wrap_avcodec_find_decoder(AV_CODEC_ID_VP9);
}
#endif
#include "direct_vp9.h"

// The caller serializes decode and flush on the loader's host stack.
// Reserve room for decoder references and all outstanding pictures in the
// same bounded loan. AVFrame references protect the planes until release.
enum { BR_REF_COUNT=14+BR_VP9_OUTPUTS };
extern void *br_video_alloc(size_t,size_t);
extern void br_video_free(void *);
static struct {
    AVCodecContext *context;
    AVFrame *picture[BR_VP9_OUTPUTS];
    AVPacket *packet;
    uint8_t *storage;
    unsigned char busy[BR_REF_COUNT], initialized[BR_REF_COUNT];
    int width,height,stride;
    uint8_t *work;
    unsigned slots, slot_size[2], hits, misses, no_frame;
    unsigned char in_use[2][3];
} sw;

// Only the VP9 object's large tile arrays use these slots. The ordinary
// heap can fragment when the player alternates between two-pass and
// single-pass pictures. Each frame worker gets room for both arrays.
static void *sw_work(unsigned kind,size_t bytes) {
    if (!sw.work || bytes<(256u<<10) || bytes>sw.slot_size[kind]) return NULL;
    for (unsigned i=0;i<sw.slots;i++) {
        if (__atomic_exchange_n(&sw.in_use[kind][i],1,__ATOMIC_ACQUIRE)) continue;
        __atomic_fetch_add(&sw.hits,1,__ATOMIC_RELAXED);
        return sw.work+i*(sw.slot_size[0]+sw.slot_size[1])+(kind?sw.slot_size[0]:0);
    }
    __atomic_fetch_add(&sw.misses,1,__ATOMIC_RELAXED);
    return NULL;
}

void *br_vp9_mallocz(size_t bytes) {
    void *ptr=sw_work(0,bytes);
    return ptr ? memset(ptr,0,bytes) : av_mallocz(bytes);
}

void *br_vp9_malloc_array(size_t n,size_t size) {
    if (size && n>SIZE_MAX/size) return NULL;
    void *ptr=sw_work(1,n*size);
    return ptr ? ptr : av_malloc_array(n,size);
}

void br_vp9_freep(void *address) {
    void *ptr;
    memcpy(&ptr,address,sizeof ptr);
    if (ptr && sw.work) {
        for (unsigned i=0;i<sw.slots;i++) {
            uint8_t *base=sw.work+i*(sw.slot_size[0]+sw.slot_size[1]);
            if (ptr==base || ptr==base+sw.slot_size[0]) {
                unsigned kind=ptr!=base;
                ptr=NULL;
                memcpy(address,&ptr,sizeof ptr);
                __atomic_store_n(&sw.in_use[kind][i],0,__ATOMIC_RELEASE);
                return;
            }
        }
    }
    av_freep(address);
}

unsigned br_sw_stats(unsigned *misses,unsigned *no_frame) {
    *misses=__atomic_load_n(&sw.misses,__ATOMIC_RELAXED);
    *no_frame=__atomic_load_n(&sw.no_frame,__ATOMIC_RELAXED);
    return __atomic_load_n(&sw.hits,__ATOMIC_RELAXED);
}

static void sw_release(void *opaque,uint8_t *pixels) {
    (void)pixels;
    __atomic_store_n((unsigned char *)opaque,0,__ATOMIC_RELEASE);
}

static int sw_picture(AVCodecContext *ctx,AVFrame *f,int flags) {
    (void)flags;
    if (f->width!=sw.width || f->height!=sw.height ||
        (f->format!=AV_PIX_FMT_YUV420P && f->format!=AV_PIX_FMT_YUVJ420P))
        return AVERROR(EINVAL);
    int w=f->width,h=f->height,align[AV_NUM_DATA_POINTERS]={0};
    avcodec_align_dimensions2(ctx,&w,&h,align);
    for(int k=0;k<3;k++) if (align[k] && 128%align[k]) return AVERROR(EINVAL);
    int bytes=av_image_get_buffer_size(f->format,w,h,128);
    if (bytes<=0 || bytes>sw.stride-AV_INPUT_BUFFER_PADDING_SIZE) return AVERROR(EINVAL);
    // get_buffer2 and the final reference release can run on different
    // codec workers. Publish initialization and pixels before reusing a slot.
    for (int i=0;i<BR_REF_COUNT;++i) {
        if (__atomic_exchange_n(&sw.busy[i],1,__ATOMIC_ACQUIRE)) continue;
        uint8_t *ptr=sw.storage+(size_t)i*sw.stride;
        // Only touch slots actually used by the stream. No large clear
        // when the player opens another movie during a menu transition.
        if (!sw.initialized[i]) {
            memset(ptr,0,(size_t)bytes+AV_INPUT_BUFFER_PADDING_SIZE);
            sw.initialized[i]=1;
        }
        AVBufferRef *ref=av_buffer_create(ptr,sw.stride,sw_release,&sw.busy[i],0);
        if (!ref) {
            sw_release(&sw.busy[i],ptr);
            return AVERROR(ENOMEM);
        }
        if (av_image_fill_arrays(f->data,f->linesize,ptr,f->format,w,h,128)!=bytes) {
            av_buffer_unref(&ref);
            return AVERROR(EINVAL);
        }
        f->buf[0]=ref;
        f->extended_data=f->data;
        return 0;
    }
    __atomic_fetch_add(&sw.no_frame,1,__ATOMIC_RELAXED);
    return AVERROR(ENOMEM);
}

void br_sw_close(void) {
    av_packet_free(&sw.packet);
    for (int i=0;i<BR_VP9_OUTPUTS;i++) av_frame_free(&sw.picture[i]);
    avcodec_free_context(&sw.context);
    br_video_free(sw.storage);
    memset(&sw,0,sizeof sw);
}

int br_sw_open(int w,int h,unsigned threads) {
    if (!threads || threads>3) return AVERROR(EINVAL);
    if (sw.context || w<2 || h<2 || w>1920 || h>1080 || ((w|h)&1)) return AVERROR(EINVAL);
    const AVCodec *codec=avcodec_find_decoder(AV_CODEC_ID_VP9);
    if (!codec) return AVERROR_DECODER_NOT_FOUND;
    sw.width=w; sw.height=h;
    const int small=w<=1280 && h<=720;
    sw.stride=(small ? 1792 : 3584)<<10;
    sw.slots=threads>1 ? threads : 0;
    // 8-bit I420, up to 510 superblocks and 32,400 VP9Block entries.
    sw.slot_size[0]=(small ? 3200u : 6400u)<<10;
    sw.slot_size[1]=(small ? 1152u : 2304u)<<10;
    size_t pictures=BR_REF_COUNT*(size_t)sw.stride;
    sw.storage=br_video_alloc(4096,pictures+sw.slots*(sw.slot_size[0]+sw.slot_size[1]));
    if (sw.storage && sw.slots) sw.work=sw.storage+pictures;
    for (int i=0;i<BR_VP9_OUTPUTS;i++) {
        if (!(sw.picture[i]=av_frame_alloc())) {
            br_sw_close();
            return AVERROR(ENOMEM);
        }
    }
    sw.packet=av_packet_alloc();
    if (!sw.packet || !sw.storage) {
        br_sw_close();
        return AVERROR(ENOMEM);
    }
    // The loan is a bump allocator. Reuse its storage even if the host
    // cannot start workers and we have to open a fresh synchronous context.
    int rc=AVERROR(ENOMEM);
    for (;;) {
        sw.context=avcodec_alloc_context3(codec);
        if (!sw.context) break;
        sw.context->width=w; sw.context->height=h;
        sw.context->max_pixels=1920*1088;
        sw.context->thread_count=threads;
        sw.context->thread_type=threads>1 ? FF_THREAD_FRAME : 0;
        sw.context->get_buffer2=sw_picture;
        rc=avcodec_open2(sw.context,codec,NULL);
        if (!rc) return 0;
        avcodec_free_context(&sw.context);
        if (threads==1) break;
        threads=1;
    }
    br_sw_close();
    return rc;
}

unsigned br_sw_threads(void) {
    return sw.context && (sw.context->active_thread_type&FF_THREAD_FRAME)
        ? (unsigned)sw.context->thread_count : 1;
}

void br_sw_release(unsigned slot) {
    if (slot<BR_VP9_OUTPUTS && sw.picture[slot]) av_frame_unref(sw.picture[slot]);
}
void br_sw_flush(void) {
    for (int i=0;i<BR_VP9_OUTPUTS;i++) br_sw_release(i);
    avcodec_flush_buffers(sw.context);
}

_Static_assert(BR_VP9_PADDING>=AV_INPUT_BUFFER_PADDING_SIZE,"VP9 bit reader padding");
int br_sw_decode(uint8_t *data,size_t length,int64_t timestamp) {
    if (!sw.context) return AVERROR(EINVAL);
    if (!data && !length) return avcodec_send_packet(sw.context,NULL);
    if (!data || !length || length>(4u<<20)) return AVERROR(EINVAL);
    memset(data+length,0,BR_VP9_PADDING);
    AVPacket *packet=sw.packet;
    packet->data=data;
    packet->size=(int)length;
    packet->pts=packet->dts=timestamp;
    int rc=avcodec_send_packet(sw.context,packet);
    av_packet_unref(packet);
    return rc;
}

int br_sw_receive(unsigned slot,BrVP9Picture *out,int64_t *pts) {
    if (!sw.context || !out || !pts || slot>=BR_VP9_OUTPUTS ||
        sw.picture[slot]->buf[0]) return AVERROR(EINVAL);
    AVFrame *f=sw.picture[slot];
    int rc=avcodec_receive_frame(sw.context,f);
    if (rc==AVERROR(EAGAIN) || rc==AVERROR_EOF) return 0;
    if (rc<0) return rc;
    const int w=sw.width,h=sw.height;
    if (f->pts==AV_NOPTS_VALUE || f->width!=w || f->height!=h || (f->format!=AV_PIX_FMT_YUV420P && f->format!=AV_PIX_FMT_YUVJ420P)
        || f->linesize[0]<w || f->linesize[1]<w/2 || f->linesize[2]<w/2) {
        av_frame_unref(f);
        return AVERROR(EINVAL);
    }
    *pts=f->pts;
    for (int i=0;i<3;i++) {
        out->plane[i]=f->data[i];
        out->pitch[i]=(unsigned)f->linesize[i];
    }
    return 1;
}
