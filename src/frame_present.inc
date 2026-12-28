// The presenter owns all Begin/End calls. READY transfers the one writable
// linear buffer to the UI; QUEUED returns it. No pending image is copied or
// enqueued while the previous frame is being submitted to the display.
enum { FRAME_WAITING, FRAME_READY, FRAME_QUEUED, FRAME_SYNC };

typedef struct {
    Thread thread;
    UEvent wake, buffer_ready;
    atomic_int state;
    atomic_bool stop;
    bool started, gallery;
    Framebuffer *fb;
    int width, height;
    u32 stride;
    unsigned char *output;
    uint32_t *scratch;
    const uint16_t *screen_x;
    const Cover *brand;
#ifdef IZ_BRERUN_TEST_INSTALL
    IzNavigationTimes *times;
    uint64_t input, acquire_start, acquired, drawing, drawn;
#endif
} FramePresenter;

static bool frame_direct(const FramePresenter *frame) {
    return frame->width == WIDTH && frame->stride == WIDTH * sizeof(uint32_t);
}

static void finish_frame(FramePresenter *frame) {
    if (frame->gallery && WIDTH==1920 && HEIGHT==1080 && frame->width==1280 && frame->height==720)
        copy_gallery_compact(frame->output,frame->stride,frame->scratch,frame->brand);
    else if (!frame_direct(frame))
        copy_frame(frame->output, frame->stride, frame->width, frame->height, frame->scratch, frame->screen_x, frame->brand);
    framebufferEnd(frame->fb);
#ifdef IZ_BRERUN_TEST_INSTALL
    if (frame->input) {
        // Begin may have completed before this input. Charge only the part of
        // buffer unavailability after the input; End is the actual SDK return.
        const uint64_t start = frame->acquire_start > frame->input ? frame->acquire_start : frame->input;
        const uint64_t waited = frame->acquired > start ? frame->acquired - start : 0;
        iz_navigation_sample(frame->times,frame->input,frame->drawing - waited,frame->drawing,frame->drawn,
                             armTicksToNs(armGetSystemTick()));
        frame->input = 0;
    }
#endif
}

static void present_frames(void *context) {
    FramePresenter *frame = context;
    while (!atomic_load_explicit(&frame->stop, memory_order_acquire)) {
#ifdef IZ_BRERUN_TEST_INSTALL
        frame->acquire_start = armTicksToNs(armGetSystemTick());
#endif
        frame->output = framebufferBegin(frame->fb, &frame->stride);
#ifdef IZ_BRERUN_TEST_INSTALL
        frame->acquired = armTicksToNs(armGetSystemTick());
#endif
        if (!frame->output) {
            // No outstanding buffer. Let the UI retry via the ordinary API.
            atomic_store_explicit(&frame->state, FRAME_SYNC, memory_order_release);
            ueventSignal(&frame->buffer_ready);
            return;
        }
        atomic_store_explicit(&frame->state, FRAME_READY, memory_order_release);
        ueventSignal(&frame->buffer_ready);
        waitSingle(waiterForUEvent(&frame->wake), UINT64_MAX);
        if (atomic_load_explicit(&frame->state, memory_order_acquire) == FRAME_QUEUED) {
            finish_frame(frame);
        } else {
            // Shutdown with a prefetched buffer. The SDK requires every
            // successful Begin to be paired, even if the UI chose to exit.
            framebufferEnd(frame->fb);
            return;
        }
    }
}

static void start_presenter(FramePresenter *frame) {
    atomic_init(&frame->state, FRAME_WAITING);
    atomic_init(&frame->stop, false);
    ueventCreate(&frame->wake, true);
    ueventCreate(&frame->buffer_ready, true);
    Result rc = threadCreate(&frame->thread, present_frames, frame, NULL, 0x10000, 0x2f, -2);
    if (R_SUCCEEDED(rc)) {
        rc = threadStart(&frame->thread);
        if (R_FAILED(rc)) threadClose(&frame->thread);
    }
    frame->started = R_SUCCEEDED(rc);
    if (!frame->started) atomic_store(&frame->state, FRAME_SYNC);
}

static bool frame_available(FramePresenter *frame) {
    const int state = atomic_load_explicit(&frame->state, memory_order_acquire);
    if (state != FRAME_SYNC) return state == FRAME_READY;
#ifdef IZ_BRERUN_TEST_INSTALL
    frame->acquire_start = armTicksToNs(armGetSystemTick());
#endif
    frame->output = framebufferBegin(frame->fb, &frame->stride);
#ifdef IZ_BRERUN_TEST_INSTALL
    frame->acquired = armTicksToNs(armGetSystemTick());
#endif
    return frame->output != NULL;
}

static void wait_for_next_poll(FramePresenter *frame, bool dirty, uint64_t timeout_ns) {
    if (dirty && frame->started) {
        // Discard the previous grant, then look again. A new grant on either
        // side of this check is seen in state or wakes the bounded wait.
        ueventClear(&frame->buffer_ready);
        const int state = atomic_load_explicit(&frame->state, memory_order_acquire);
        if (state == FRAME_READY) return;
        if (state != FRAME_SYNC) {
            waitSingle(waiterForUEvent(&frame->buffer_ready), timeout_ns);
            return;
        }
    }
    svcSleepThread(timeout_ns);
}

static void submit_frame(FramePresenter *frame) {
    if (atomic_load_explicit(&frame->state, memory_order_acquire) == FRAME_SYNC) {
        finish_frame(frame);
        return;
    }
    atomic_store_explicit(&frame->state, FRAME_QUEUED, memory_order_release);
    ueventSignal(&frame->wake);
}

static void stop_presenter(FramePresenter *frame) {
    if (!frame->started) return;
    atomic_store_explicit(&frame->stop, true, memory_order_release);
    ueventSignal(&frame->wake);
    threadWaitForExit(&frame->thread);
    threadClose(&frame->thread);
}
