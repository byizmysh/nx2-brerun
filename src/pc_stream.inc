// SPDX-License-Identifier: GPL-2.0-only
// One worker owns socket I/O during play. The game has its own TLS, and
// callers can leave on timeout without lending a pointer to a pending recv.
enum { PC_IDLE, PC_REQUEST, PC_DONE, PC_FAILED, PC_STOP };
typedef struct {
    Thread thread;
    unsigned state, image;
    uint64_t offset;
    size_t bytes;
    unsigned char data[256 * 1024];
} PcReadJob;
static PcReadJob *pc_job;
static bool pc_connected;

static unsigned pc_state(PcReadJob *job) {
    return __atomic_load_n(&job->state, __ATOMIC_ACQUIRE);
}
static void pc_wake(PcReadJob *job, unsigned state) {
    __atomic_store_n(&job->state, state, __ATOMIC_RELEASE);
    svcSignalToAddress(&job->state, SignalType_Signal, 0, 1);
}
static bool pc_stopping(void *unused) {
    (void)unused;
    return pc_job && pc_state(pc_job) == PC_STOP;
}
static void pc_reads(void *ctx) {
    PcReadJob *job = ctx;
    for (;;) {
        const unsigned state = pc_state(job);
        if (state == PC_FAILED || state == PC_STOP) return;
        if (state != PC_REQUEST) {
            svcWaitForAddress(&job->state, ArbitrationType_WaitIfEqual, state, 1000000000);
            continue;
        }
        const bool ok = virtual_romfs_read(rom.images[job->image], job->offset, job->data, job->bytes);
        unsigned pending = PC_REQUEST;
        if (!__atomic_compare_exchange_n(&job->state, &pending, ok ? PC_DONE : PC_FAILED, false,
                                         __ATOMIC_RELEASE, __ATOMIC_RELAXED)) return;
        svcSignalToAddress(&job->state, SignalType_Signal, 0, 1);
    }
}
static bool start_pc_reads(void) {
    pc_job = calloc(1, sizeof *pc_job);
    if (!pc_job) return false;
    if (R_SUCCEEDED(threadCreate(&pc_job->thread, pc_reads, pc_job, NULL, 0x40000, 0x2c, -2))) {
        if (R_SUCCEEDED(threadStart(&pc_job->thread))) return true;
        threadClose(&pc_job->thread);
    }
    free(pc_job);
    pc_job = NULL;
    return false;
}
static bool stop_pc_reads(void) {
    if (!pc_job) return true;
    pc_wake(pc_job, PC_STOP);
    if (R_FAILED(svcWaitSynchronizationSingle(pc_job->thread.handle, 6000000000LL))) return false;
    threadClose(&pc_job->thread);
    free(pc_job);
    pc_job = NULL;
    return true;
}
// Called with rom_busy held. A failed transfer stays closed until relaunch.
static bool read_pc_image(unsigned image, uint64_t at, unsigned char *dst, size_t length) {
    PcReadJob *job = pc_job;
    if (!job || image>=sizeof rom.images/sizeof *rom.images || !rom.images[image] ||
        (!dst && length) || length>UINT64_MAX-at) return false;
    while (length) {
        const size_t n = length < sizeof job->data ? length : sizeof job->data;
        if (pc_state(job) >= PC_FAILED) return false;
        job->image = image;
        job->offset = at;
        job->bytes = n;
        pc_wake(job, PC_REQUEST);
        const uint64_t start = armGetSystemTick();
        while (pc_state(job) == PC_REQUEST) {
            if (armGetSystemTick() - start > armNsToTicks(12000000000ULL)) {
                pc_wake(job, PC_STOP);
                return false;
            }
            svcWaitForAddress(&job->state, ArbitrationType_WaitIfEqual, PC_REQUEST, 100000000);
        }
        if (pc_state(job) != PC_DONE) return false;
        memcpy(dst, job->data, n);
        at += n;
        dst += n;
        length -= n;
    }
    return true;
}
