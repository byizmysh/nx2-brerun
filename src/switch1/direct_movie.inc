// SPDX-License-Identifier: GPL-2.0-only
// Switch 1 Direct uses the public movie::Decoder ABI. Keep the native
// constructor, virtual table, allocator and destructor paired. The buffer
// and MediaData accessors follow BreRun r129's existing player convention.
#include "direct_movie_queue.h"
#ifndef BR_MOVIE_HOST_TEST
static bool br_remote_memory(u64 *limit,u64 *used) {
    if (*(const volatile u16 *)((const u8 *)armGetTls()+0x100)) return false;
    return R_SUCCEEDED(svcGetInfo(limit,31,CUR_PROCESS_HANDLE,0)) &&
           R_SUCCEEDED(svcGetInfo(used,32,CUR_PROCESS_HANDLE,0));
}
#endif

typedef struct {
    MovieCommand command;
    void *owner;
    MovieRequest *request;
    u32 result;
} MovieCall;

void nx2_on_stack(const u64 *, u32, void (*)(const u64 *, u32), void *);
static void movie_host_stack(const u64 *data, u32 count) {
    (void)count;
    MovieCall *call = (MovieCall *)data;
    call->result = movie_process(call->command, call->owner, call->request);
}

#ifndef BR_MOVIE_HOST_TEST
static void movie_take(u32 *lock) {
    u32 unlocked = 0;
    if (!__atomic_compare_exchange_n(lock, &unlocked, 1, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        while (__atomic_exchange_n(lock, 2, __ATOMIC_ACQUIRE) != 0) {
            if (R_FAILED(svcWaitForAddress(lock, ArbitrationType_WaitIfEqual, 2, 1000000)) &&
                __atomic_load_n(lock, __ATOMIC_RELAXED) == 2)
                svcSleepThread(50000);
        }
    }
}

static void movie_give(u32 *lock) {
    if (__atomic_exchange_n(lock, 0, __ATOMIC_RELEASE) == 2)
        svcSignalToAddress(lock, SignalType_Signal, 0, -1);
}

#endif
static u32 movie_host(MovieCommand command, void *owner, MovieRequest *request) {
    static _Alignas(16) u8 stack[1 << 20];
    u8 *top = stack + sizeof stack;
    MovieCall call = {command, owner, request, MV_BAD_STATE};
    nx2_on_stack((const u64 *)&call, 0, movie_host_stack, top - 64);
    return call.result;
}
static u32 (*movie_on_host)(MovieCommand, void *, MovieRequest *);

static u32 movie_lock;
static unsigned movie_prior;
static char movie_build_id[65];
static u32 movie_errors;
int br_movie_output_failed(void) {
    return __atomic_load_n(&movie_errors,__ATOMIC_RELAXED)!=0;
}
void br_movie_build(const char *id) {
    size_t n=strnlen(id,64);
    memcpy(movie_build_id,id,n);
    movie_build_id[n]=0;
}
void br_movie_previous(const char *path) {
    BrMovieHistory prior;
    FILE *f=path && *movie_build_id ? fopen(path,"rb") : NULL;
    movie_prior=br_movie_history(f,movie_build_id,&prior) ? prior.remote_mib : 0;
    if (f) fclose(f);
    if (movie_prior) nx2_log("[movie] VP9 previous texture retry budget=%u MiB\n",(u64)movie_prior);
}
static bool movie_memory(const char *stage) {
    u64 total=0,used=0;
    if (!br_remote_memory(&total,&used)) return false;
    nx2_log("[movie] VP9 %s remote limit=%u used=%u free=%u KiB\n",stage,total>>10,used>>10,
            total>=used ? (total-used)>>10 : 0ull);
    return br_movie_retry(movie_prior,total,used);
}
void br_movie_output_error(void) {
    if (!br_player_vp9() || __atomic_fetch_add(&movie_errors,1,__ATOMIC_RELAXED)>=2) return;
    nx2_log("[movie] VP9 SDK output FA66F\n");
    movie_memory("failure");
}

static u32 movie_call(MovieCommand command, void *owner, MovieRequest *r) {
    if (!owner || (command != MV_ATTACH && !movie_slot(owner))) return MV_NATIVE;
    movie_take(&movie_lock);
    MovieDecoder *d=movie_slot(owner);
    if (d && (command==MV_DESTROY || (command==MV_CONFIGURE && !d->running))) br_texture_close();
    u32 result=movie_on_host(command,owner,r);
    d=movie_slot(owner);
    if (command==MV_CONFIGURE && d && !d->running) {
        if (!result && !br_texture_open(d->width,d->height)) result=MV_BAD_STATE;
        if (result) {
            // No packet has been accepted yet. Restore the SDK's own event
            // registration and let it configure the unmodified native object.
            nx2_log("[movie] VP9 transfer failed at setup rc=%x, restoring SDK\n",(u64)result);
            r->events=d->events;
            br_texture_close();
            movie_on_host(MV_DESTROY,owner,NULL);
            d=NULL;
            result=MV_NATIVE;
        } else {
            nx2_log("[movie] VP9 hardware transfer ready %ux%u\n",(u64)d->width,(u64)d->height);
            movie_memory("ready");
        }
    }
    if (!result && command==MV_GET_OUTPUT && d) {
        const VideoFrame *frame=&d->frames[r->index].frame;
        const bool eos=(r->flags&MV_EOS)!=0;
        if (!eos && !br_texture_submit(r->data,r->device,r->sync,frame->planes[0],frame->pitches[0],
                                       frame->planes[1],frame->pitches[1],frame->width,frame->height))
            result=movie_on_host(MV_GPU_ERROR,owner,r);
        else if (!eos && !d->delivered) {
            d->delivered=true;
            nx2_log("[movie] VP9 transfer texture delivered\n");
            movie_memory("delivered");
        }
        // Keep the index reserved until ReleaseOutputBufferIndex or a flush.
    }
    // SDK events are borrowed until stop or destruction. Dispatch in game
    // context, after the host stack has unwound, format before output.
    if (r && r->notify && d && d->events) {
        void (*signal)(void *) = nx2_symbol("_ZN2nn2os11SignalEventEPNS0_9EventTypeE");
        if (signal) for (int i = 3; i >= 0; --i)
            if ((r->notify & (1u << i)) && d->events[i]) signal(d->events[i]);
    }
    movie_give(&movie_lock);
    return result;
}

#define MOVIE_PREFIX "_ZN5movie7Decoder"
#define MOVIE_CTOR "C1ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeEi"
#define MOVIE_ORIGINAL(method) nx2_symbol(MOVIE_PREFIX method)

enum {
    M_CONFIG = 1, M_EVENTS = 2, M_START = 4, M_STOP = 8, M_TAKE_IN = 16,
    M_GET_IN = 32, M_SEND = 64, M_TAKE_OUT = 128, M_GET_OUT = 256,
    M_RELEASE = 512, M_DESTROY = 1024, M_REQUIRED = 2047
};
static u32 movie_bound;

static bool movie_api_ready(void) {
    return movie_bound == M_REQUIRED &&
        nx2_symbol("_ZN2nn2os11SignalEventEPNS0_9EventTypeE") &&
        nx2_symbol("_ZNK5movie9MediaData9FindInt32EPKcPi") &&
        nx2_symbol("_ZN5movie9MediaData8SetInt32EPKci") &&
        nx2_symbol("_ZN5movie6Buffer18SetDataAndCapacityEPvm") &&
        nx2_symbol("_ZN5movie6Buffer8SetRangeEii") &&
        (nx2_symbol("_ZNK5movie6Buffer4BaseEv") || nx2_symbol("_ZN5movie6Buffer4BaseEv")) &&
        (nx2_symbol("_ZNK5movie6Buffer8CapacityEv") || nx2_symbol("_ZN5movie6Buffer8CapacityEv"));
}

static void movie_constructor(void *self, int type, int format, int mode, int priority) {
    void (*original)(void *, int, int, int, int) = MOVIE_ORIGINAL(MOVIE_CTOR);
    original(self, type, format, mode, priority);
    if (type != MV_CODEC_VP9) {
        static u32 reported;
        if (__atomic_fetch_add(&reported, 1, __ATOMIC_RELAXED) < 3)
            nx2_log("[movie] native type=%u format=%u mode=%u\n", (u64)type, (u64)format, (u64)mode);
        return;
    }
    const bool retry = movie_memory("before");
    const bool managed = retry && format == MV_FORMAT_TEXTURE && mode == MV_MODE_TEXTURE && br_player_vp9() &&
                         movie_api_ready() && !movie_call(MV_ATTACH, self, NULL);
    nx2_log("[movie] VP9 format=%u mode=%u methods=%x transfer=%u\n",
            (u64)format, (u64)mode, (u64)movie_bound, (u64)managed);
}

#define MOVIE_DESTROY(fn, suffix) \
    static void fn(void *self) { \
        movie_call(MV_DESTROY, self, NULL); \
        void (*original)(void *) = MOVIE_ORIGINAL(suffix); \
        original(self); \
    }
MOVIE_DESTROY(movie_delete, "D0Ev")
MOVIE_DESTROY(movie_destroy, "D1Ev")
MOVIE_DESTROY(movie_base_destroy, "D2Ev")
#undef MOVIE_DESTROY

static u32 movie_configure(void *self, void *format) {
    if (movie_call(MV_MANAGED, self, NULL) == MV_NATIVE) {
        u32 (*original)(void *, void *) = MOVIE_ORIGINAL("9ConfigureEPNS_9MediaDataE");
        return original(self, format);
    }
    if (!format) return MV_INVALID;
    MovieRequest request = {0};
    int (*find)(const void *, const char *, int *) = nx2_symbol("_ZNK5movie9MediaData9FindInt32EPKcPi");
    find(format, "width", &request.width);
    find(format, "height", &request.height);
    find(format, "frame-rate", &request.rate);
    u32 rc=movie_call(MV_CONFIGURE,self,&request);
    if (rc!=MV_NATIVE) return rc;
    if (request.events) {
        u32 (*events)(void *,void **) = MOVIE_ORIGINAL("20RegisterClientEventsEPNS_13DecoderEventsE");
        if ((rc=events(self,request.events))!=0) return rc;
    }
    u32 (*original)(void *,void *)=MOVIE_ORIGINAL("9ConfigureEPNS_9MediaDataE");
    return original(self,format);
}

static u32 movie_events(void *self, void **events) {
    MovieRequest request = {.events = events};
    const u32 result = movie_call(MV_EVENTS, self, &request);
    if (result != MV_NATIVE) return result;
    u32 (*original)(void *, void **) = MOVIE_ORIGINAL("20RegisterClientEventsEPNS_13DecoderEventsE");
    return original ? original(self, events) : MV_BAD_STATE;
}

#define MOVIE_CONTROL(fn, command, name) \
    static u32 fn(void *self) { \
        MovieRequest request = {0}; \
        const u32 result = movie_call(command, self, &request); \
        if (result != MV_NATIVE) return result; \
        u32 (*original)(void *) = MOVIE_ORIGINAL(name); \
        return original ? original(self) : MV_BAD_STATE; \
    }
MOVIE_CONTROL(movie_start, MV_START, "5StartEv")
MOVIE_CONTROL(movie_flush, MV_FLUSH, "5FlushEv")
MOVIE_CONTROL(movie_stop, MV_STOP, "4StopEv")
MOVIE_CONTROL(movie_reset, MV_STOP, "5ResetEv")
#undef MOVIE_CONTROL

static u32 movie_input_index(void *self, int *index, int *left) {
    MovieRequest request = {0};
    const u32 result = movie_call(MV_TAKE_INPUT, self, &request);
    if (result != MV_NATIVE) {
        if (index) *index = result ? -1 : request.index;
        if (left) *left = 0;
        return result;
    }
    u32 (*original)(void *, int *, int *) = MOVIE_ORIGINAL("23AcquireInputBufferIndexEPiS1_");
    return original ? original(self, index, left) : MV_BAD_STATE;
}

static void movie_range(void *buffer, size_t bytes) {
    void (*range)(void *, int, int) = nx2_symbol("_ZN5movie6Buffer8SetRangeEii");
    if (range && buffer) range(buffer, 0, (int)bytes);
}
static u32 movie_input_buffer(void *self, int index, void *buffer) {
    MovieRequest request = {.index = index};
    const u32 result = movie_call(MV_GET_INPUT, self, &request);
    if (result != MV_NATIVE) {
        if (result || !buffer) return result ? result : MV_INVALID;
        void (*set)(void *, void *, u64) = nx2_symbol("_ZN5movie6Buffer18SetDataAndCapacityEPvm");
        if (!set) return MV_BAD_STATE;
        set(buffer, request.data, request.bytes);
        movie_range(buffer, request.bytes);
        return 0;
    }
    u32 (*original)(void *, int, void *) = MOVIE_ORIGINAL("14GetInputBufferEiPNS_6BufferE");
    return original ? original(self, index, buffer) : MV_BAD_STATE;
}

static u32 movie_send(void *self, int index, int offset, int size, s64 time, u32 flags) {
    MovieRequest request = {.index = index, .offset = offset, .bytes = (size_t)size, .pts = time, .flags = flags};
    const u32 result = movie_call(MV_SEND, self, &request);
    if (result != MV_NATIVE) return result;
    u32 (*original)(void *, int, int, int, s64, u32) = MOVIE_ORIGINAL("24SendInputBufferForDecodeEiiilj");
    return original ? original(self, index, offset, size, time, flags) : MV_BAD_STATE;
}

static u32 movie_output_index(void *self, int *index, s64 *time, u32 *flags, int *left) {
    MovieRequest request = {0};
    const u32 result = movie_call(MV_TAKE_OUTPUT, self, &request);
    if (result != MV_NATIVE) {
        if (index) *index = result ? -1 : request.index;
        if (left) *left = request.count;
        if (!result && time) *time = request.pts;
        if (!result && flags) *flags = request.flags;
        return result;
    }
    u32 (*original)(void *, int *, s64 *, u32 *, int *) = MOVIE_ORIGINAL("24AcquireOutputBufferIndexEPiPlPjS1_");
    return original ? original(self, index, time, flags, left) : MV_BAD_STATE;
}

static u32 movie_output_format(void *self, void *format) {
    MovieRequest request = {0};
    const u32 result = movie_call(MV_FORMAT, self, &request);
    if (result == MV_NATIVE) {
        u32 (*original)(void *, void *) = MOVIE_ORIGINAL("15GetOutputFormatEPNS_9MediaDataE");
        return original ? original(self, format) : MV_BAD_STATE;
    }
    if (result || !format) return result ? result : MV_INVALID;
    void (*set)(void *, const char *, int) = nx2_symbol("_ZN5movie9MediaData8SetInt32EPKci");
    void (*rect)(void *, const char *, int, int, int, int) = nx2_symbol("_ZN5movie9MediaData7SetRectEPKciiii");
    const int w = request.width, h = request.height;
    if (!set) return MV_BAD_STATE;

    void (*set_string)(void *, const char *, const char *) = nx2_symbol("_ZN5movie9MediaData9SetStringEPKcS2_");
    if (set_string) set_string(format, "mime", "video/raw");
    set(format, "frame-rate", request.rate);
    set(format, "width", w);
    set(format, "height", h);
    set(format, "stride", w);
    set(format, "slice-height", h);
    if (rect) rect(format, "crop", 0, 0, w - 1, h - 1);
    set(format, "color-format", 0x111);
    return 0;
}

static u32 movie_output_buffer_format(void *self, int index, void *format) {
    if (movie_call(MV_MANAGED, self, NULL) != MV_NATIVE) return movie_output_format(self, format);
    u32 (*original)(void *, int, void *) = MOVIE_ORIGINAL("21GetOutputBufferFormatEiPNS_9MediaDataE");
    return original ? original(self, index, format) : MV_BAD_STATE;
}

static u32 movie_output_size(void *self, int *size, int *align) {
    MovieRequest request = {0};
    const u32 result = movie_call(MV_FORMAT, self, &request);
    if (result != MV_NATIVE) {
        if (result) return result;
        return 0x1006; // Native texture outputs do not have a byte-buffer size.
    }
    u32 (*original)(void *, int *, int *) = MOVIE_ORIGINAL("19GetOutputBufferSizeEPiS1_");
    return original ? original(self, size, align) : MV_BAD_STATE;
}

static u32 movie_output_buffer(void *self, int index, void *buffer) {
    if (movie_call(MV_MANAGED, self, NULL) == MV_NATIVE) {
        u32 (*original)(void *, int, void *) = MOVIE_ORIGINAL("15GetOutputBufferEiPNS_6BufferE");
        return original ? original(self, index, buffer) : MV_BAD_STATE;
    }
    void *(*base)(const void *) = nx2_symbol("_ZNK5movie6Buffer4BaseEv");
    if (!base) base = nx2_symbol("_ZN5movie6Buffer4BaseEv");
    void *(*device)(const void *)=nx2_symbol("_ZNK5movie6Buffer9GetNvnDevEv");
    void *(*sync)(const void *)=nx2_symbol("_ZNK5movie6Buffer10GetNvnSyncEv");
    if (!base || !buffer) return MV_INVALID;
    // In texture mode the pointer is an NVN object, never a writable byte span.
    MovieRequest request={.index=index,.data=base(buffer),
                          .device=device ? device(buffer) : NULL,.sync=sync ? sync(buffer) : NULL};
    return movie_call(MV_GET_OUTPUT,self,&request);
}

static u32 movie_output_with_format(void *self, int index, void *buffer, void *format) {
    if (movie_call(MV_MANAGED, self, NULL) == MV_NATIVE) {
        u32 (*original)(void *, int, void *, void *) = MOVIE_ORIGINAL("15GetOutputBufferEiPNS_6BufferEPNS_9MediaDataE");
        return original ? original(self, index, buffer, format) : MV_BAD_STATE;
    }
    const u32 result = movie_output_buffer(self, index, buffer);
    return !result && format ? movie_output_format(self, format) : result;
}

static u32 movie_output_copy(void *self, int index, void *dst, int *size) {
    if (movie_call(MV_MANAGED,self,NULL)!=MV_NATIVE) return MV_INVALID;
    u32 (*original)(void *, int, void *, int *) = MOVIE_ORIGINAL("15GetOutputBufferEiPvPi");
    return original ? original(self, index, dst, size) : MV_BAD_STATE;
}

static u32 movie_release(void *self, int index) {
    MovieRequest request = {.index = index};
    const u32 result = movie_call(MV_RELEASE, self, &request);
    if (result != MV_NATIVE) return result;
    u32 (*original)(void *, int) = MOVIE_ORIGINAL("24ReleaseOutputBufferIndexEi");
    return original ? original(self, index) : MV_BAD_STATE;
}

static u32 movie_last_error(void *self) {
    u32 result = movie_call(MV_ERROR, self, NULL);
    if (result != MV_NATIVE) return result;
    u32 (*original)(void *) = MOVIE_ORIGINAL("12GetLastErrorEv");
    return original(self);
}

static void *br_movie_binding(const char *name) {
    if (strncmp(name, MOVIE_PREFIX, sizeof MOVIE_PREFIX - 1)) return NULL;
    static const struct {
        const char *suffix;
        void *function;
        u32 role;
    } bindings[] = {
        {MOVIE_CTOR, movie_constructor, 0},
        {"D0Ev", movie_delete, M_DESTROY}, {"D1Ev", movie_destroy, M_DESTROY},
        {"D2Ev", movie_base_destroy, M_DESTROY},
        {"9ConfigureEPNS_9MediaDataE", movie_configure, M_CONFIG},
        {"20RegisterClientEventsEPNS_13DecoderEventsE", movie_events, M_EVENTS},
        {"19GetOutputBufferSizeEPiS1_", movie_output_size, 0},
        {"5StartEv", movie_start, M_START}, {"4StopEv", movie_stop, M_STOP},
        {"5FlushEv", movie_flush, 0}, {"5ResetEv", movie_reset, 0},
        {"23AcquireInputBufferIndexEPiS1_", movie_input_index, M_TAKE_IN},
        {"14GetInputBufferEiPNS_6BufferE", movie_input_buffer, M_GET_IN},
        {"24SendInputBufferForDecodeEiiilj", movie_send, M_SEND},
        {"24AcquireOutputBufferIndexEPiPlPjS1_", movie_output_index, M_TAKE_OUT},
        {"15GetOutputBufferEiPNS_6BufferE", movie_output_buffer, M_GET_OUT},
        {"15GetOutputBufferEiPNS_6BufferEPNS_9MediaDataE", movie_output_with_format, M_GET_OUT},
        {"15GetOutputBufferEiPvPi", movie_output_copy, M_GET_OUT},
        {"24ReleaseOutputBufferIndexEi", movie_release, M_RELEASE},
        {"15GetOutputFormatEPNS_9MediaDataE", movie_output_format, 0},
        {"21GetOutputBufferFormatEiPNS_9MediaDataE", movie_output_buffer_format, 0},
        {"12GetLastErrorEv", movie_last_error, 0},
    };
    for (unsigned i = 0; i < sizeof bindings / sizeof *bindings; ++i) {
        if (strcmp(name + sizeof MOVIE_PREFIX - 1, bindings[i].suffix)) continue;
        if (!nx2_symbol(name)) return NULL;
        if (!movie_on_host) movie_on_host = nx2_through_host(movie_host);
        if (!movie_on_host) return NULL;
        movie_bound |= bindings[i].role;
        return bindings[i].function;
    }
    return NULL;
}
#undef MOVIE_ORIGINAL
#undef MOVIE_PREFIX
#undef MOVIE_CTOR
