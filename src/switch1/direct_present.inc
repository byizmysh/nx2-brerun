// SPDX-License-Identifier: MIT
// A game's present queue need not accept drawing commands. Route only
// overlay copies through a private graphics queue in that case. Never
// replace the game's own command stream or wait for the GPU on the CPU.
enum { BR_QUEUE_BYTES = 512 << 10, BR_QUEUE_COUNT = 32, BR_FENCES = 8 };
_Static_assert(OV_RB_AT + 3 * HUD_BYTES + BR_QUEUE_BYTES <= NX2_OVERLAY_POOL,
               "overlay queue storage overlaps the readback pool");
static struct {
    u64 restricted[BR_QUEUE_COUNT];
    u32 lock, count;
    int overflow, ready;
    unsigned turn;
    const char *failure;
    u64 required;
    _Alignas(64) u8 commands[16384], sync[BR_FENCES][2][512];
    FnN wait;
} br_present;

static void br_queue_seen(u64 queue, u64 builder) {
    if (!queue) return;
    unsigned flags = 0;
    if (builder && real_get) {
        void *device = fps_device;
        if (!device) {
            FnN which = (FnN)real_get(NULL, "nvnQueueBuilderGetDevice");
            if (which) device = (void *)which(builder,0,0,0,0,0);
            if (device) fps_device = device;
        }
        FnN query = (FnN)real_get(device, "nvnQueueBuilderGetFlags");
        if (query) flags = (u32)query(builder,0,0,0,0,0);
    }
    nx2_spin_lock(&br_present.lock);
    unsigned i = 0;
    while (i < br_present.count && br_present.restricted[i] != queue) ++i;
    if (flags & (4u | 16u)) { // compute-only or copy-only
        if (i == BR_QUEUE_COUNT) br_present.overflow = 1;
        else if (i == br_present.count) br_present.restricted[br_present.count++] = queue;
    } else if (i < br_present.count) {
        br_present.restricted[i] = br_present.restricted[--br_present.count];
    }
    nx2_spin_unlock(&br_present.lock);
    if (queue == fps.gpu_queue) fps.gpu_queue = fps.gstarted = 0;
}

static int br_restricted(u64 queue) {
    nx2_spin_lock(&br_present.lock);
    int found = br_present.overflow;
    for (unsigned i=0; i<br_present.count && !found; ++i)
        found = br_present.restricted[i] == queue;
    nx2_spin_unlock(&br_present.lock);
    return found;
}

static int br_create_copy_queue(void) {
    br_present.failure = "driver functions or storage";
    if (!fps.sync_init || !fps.fence || !fps.flush || !fps.storage || !fps_device || !real_get)
        return 0;
#define BR_Q(proc) ((FnN)real_get(fps_device, "nvn" proc))
    FnN defaults = BR_Q("QueueBuilderSetDefaults"), device = BR_Q("QueueBuilderSetDevice");
    FnN memory = BR_Q("QueueBuilderSetQueueMemory"), size = BR_Q("QueueBuilderGetQueueMemorySize");
    FnN compute = BR_Q("QueueBuilderSetComputeMemorySize"), flags = BR_Q("QueueBuilderSetFlags");
    FnN tracing = BR_Q("QueueBuilderSetRayTracingMemorySize"), init = BR_Q("QueueInitialize");
    FnN drop = BR_Q("SyncFinalize");
    br_present.wait = BR_Q("QueueWaitSync");
#undef BR_Q
    if (!defaults || !device || !memory || !size || !init || !drop || !br_present.wait) return 0;
    _Alignas(64) u8 builder[1024] = {0};
    const u64 b = (u64)builder, dev = (u64)fps_device;
    defaults(b,0,0,0,0,0);
    device(b,dev,0,0,0,0);
    if (flags) flags(b,3,0,0,0,0);
    if (compute) compute(b,0,0,0,0,0);
    if (tracing) tracing(b,0,0,0,0,0);
    const u64 bytes = size(b,0,0,0,0,0);
    br_present.required = bytes;
    if (!bytes || bytes > BR_QUEUE_BYTES) {
        br_present.failure = "queue memory";
        return 0;
    }
    u8 *storage = fps.storage + NX2_OVERLAY_POOL - BR_QUEUE_BYTES;
    memset(storage,0,BR_QUEUE_BYTES);
    memory(b,(u64)storage,(bytes+4095u)&~4095ull,0,0,0);
    unsigned n = 0;
    for (; n < BR_FENCES * 2; ++n)
        if (!(fps.sync_init((u64)br_present.sync[n/2][n%2],dev,0,0,0,0) & 255)) break;
    if (n == BR_FENCES * 2 && (init((u64)br_present.commands,b,0,0,0,0) & 255)) return 1;
    br_present.failure = n == BR_FENCES * 2 ? "queue initialization" : "sync initialization";
    while (n) {
        --n;
        drop((u64)br_present.sync[n/2][n%2],0,0,0,0,0);
    }
    return 0;
}

static int br_can_present(u64 queue) {
    if (!br_restricted(queue)) return 1;
    if (!br_present.ready) {
        br_present.ready = br_create_copy_queue() ? 1 : -1;
        if (br_present.ready == 1)
            nx2_log("[overlay] restricted present queue %x, using graphics queue (%u bytes)\n",
                    queue, br_present.required);
        else
            nx2_log("[overlay] restricted present queue %x, no graphics queue: %s (%u bytes), input passed through\n",
                    queue, br_present.failure, br_present.required);
    }
    return br_present.ready == 1;
}

static void br_handoff(u64 from, u64 to, u64 sync) {
    fps.fence(from,sync,0,1,0,0);
    fps.flush(from,0,0,0,0,0);
    br_present.wait(to,sync,0,0,0,0);
}

static void br_copy(u64 queue, u64 handle) {
    if (!handle) return;
    if (!br_restricted(queue)) {
        fps.submit(queue,1,(u64)&handle,0,0,0);
        return;
    }
    if (br_present.ready != 1) return;
    const unsigned i = br_present.turn++ % BR_FENCES;
    const u64 gfx = (u64)br_present.commands;
    br_handoff(queue,gfx,(u64)br_present.sync[i][0]);
    fps.submit(gfx,1,(u64)&handle,0,0,0);
    br_handoff(gfx,queue,(u64)br_present.sync[i][1]);
}
