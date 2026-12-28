// SPDX-License-Identifier: MIT
// Switch 1 Direct. Keep the extra pages in the loader's heap, outside the
// game's allocations. The loader trims that heap before handing off to NVN.
enum {
    BR_POOL_LIMIT = 128,
    BR_REFUSAL_LIMIT = 32,
    BR_POOL_BYTES = 320 * 1024 * 1024,
    BR_POOL_ALIGNMENT = 65536,
    BR_POOL_PAGES = BR_POOL_BYTES / BR_POOL_ALIGNMENT,
    BR_POOL_GPU_RENDER = 0x01 | 0x20 | 0x80 // CPU inaccessible, GPU cached, compressible
};
typedef struct {
    u64 object;
    uintptr_t base;
    size_t size;
    void *device;
} BrLivePool;

static struct {
    u32 lock;
    u32 submitted;
    u8 *storage;
    unsigned pages;
    unsigned active;
    unsigned initialized;
    unsigned reports;
    unsigned ready, peak, biggest, shortfalls, rejected;
    unsigned sampled, sampled_active, sampled_rejected;
    u64 sample_ms;
    u64 refusal_count;
    struct { u64 first, last; } refusals[BR_REFUSAL_LIMIT];
    u64 owners[BR_POOL_PAGES];
    BrLivePool live[BR_POOL_LIMIT];
} br_pools;

// The service may run on another thread. Match only a refusal recorded
// during this specific driver call, with the exact inclusive byte range.
// Losing an event to a full ring leaves the original failure intact.
void br_note_graphics_refusal(u64 first, u64 last) {
    if (!br_pools.storage) return;
    nx2_spin_lock(&br_pools.lock);
    const unsigned i = br_pools.refusal_count % BR_REFUSAL_LIMIT;
    br_pools.refusals[i].first = first;
    br_pools.refusals[i].last = last;
    __atomic_add_fetch(&br_pools.refusal_count, 1, __ATOMIC_RELEASE);
    nx2_spin_unlock(&br_pools.lock);
}

static int br_pool_refused(BrLivePool pool, u64 before) {
    int match = 0;
    nx2_spin_lock(&br_pools.lock);
    const u64 end = br_pools.refusal_count;
    if (end - before <= BR_REFUSAL_LIMIT) {
        for (u64 n = before; n != end; ++n) {
            const unsigned i = n % BR_REFUSAL_LIMIT;
            if (br_pools.refusals[i].first != pool.base ||
                br_pools.refusals[i].last != pool.base + pool.size - 1) continue;
            br_pools.refusals[i].first = 0;
            match = 1;
            break;
        }
    }
    nx2_spin_unlock(&br_pools.lock);
    return match;
}

static void br_render_presented(void) {
    if (!__atomic_exchange_n(&br_pools.submitted, 1, __ATOMIC_RELAXED))
        nx2_log("[direct] first frame submission returned\n");
}

// Take only room the loader would otherwise trim. Leave space for BSS,
// the unpack cache and main stack. Return the exact charge to the loader
// so that this reserve is counted once in the existing 512 MiB allowance.
u64 br_prepare_graphics_storage(u64 title, int compat) {
    if (!compat || (title >> 56) != 1 || br_pools.storage) return 0;
    const u64 end = nx2_game_room_end();
    const u64 base = (u64)nx2_big_at;
    if (!base || end < base || end - base >= nx2_big_size) return 0;
    const u64 spare = nx2_big_size - (end - base);
    // The loader trims in 2 MiB increments. Leave a further 2 MiB so
    // there is still a free tail for the trim pass.
    const u64 available = spare > (2ull << 20) ? (spare - (2ull << 20)) & ~0x1fffffull : 0;
    u64 bytes = available < BR_POOL_BYTES ? available : BR_POOL_BYTES;
    // A configured or learned heap skips the automatic 512 MiB allowance.
    // Protect that heap, the compatibility block and at least 192 MiB of
    // headroom even if the title asks for more than fits.
    if (nx2_game_cfg_mb) {
        extern u64 nx2_compat_block;
        extern u64 nx2_heap_given_now(void);
        const u64 given = nx2_heap_given_now() + available;
        const u64 keep = nx2_compat_block + (((u64)nx2_game_cfg_mb + nx2_game_room_mb + 192) << 20);
        const u64 extra = given > keep ? (given - keep) & ~0x1fffffull : 0;
        if (extra < bytes) bytes = extra;
    }
    void *raw = bytes >= (32u << 20) ? nx2_big_alloc(bytes, 1) : NULL;
    if (!raw) {
        nx2_log("[direct] separate render storage unavailable\n");
        return 0;
    }
    const uintptr_t mask = BR_POOL_ALIGNMENT - 1;
    const uintptr_t padding = (-(uintptr_t)raw) & mask;
    br_pools.storage = (u8 *)raw + padding;
    br_pools.pages = (unsigned)((bytes - padding) / BR_POOL_ALIGNMENT);
    __atomic_store_n(&br_pools.ready, 1, __ATOMIC_RELEASE);
    nx2_log("[direct] separate render storage: %u MiB reserved, %u pages\n",
            bytes >> 20, (u64)br_pools.pages);
    return bytes;
}

// Single consumer, called by the existing log worker. Never wait for the
// driver lock during shutdown. Both pending and accepted pages consume space.
size_t br_pool_sample(char *out, size_t cap, u64 ms, int terminal) {
    if (!out || !cap || !__atomic_load_n(&br_pools.ready, __ATOMIC_ACQUIRE)) return 0;
    if (!terminal && br_pools.sampled && ms >= br_pools.sample_ms && ms - br_pools.sample_ms < 5000) return 0;
    if (__atomic_exchange_n(&br_pools.lock, 1u, __ATOMIC_ACQUIRE)) return 0;
    const unsigned total = br_pools.pages, active = br_pools.active, peak = br_pools.peak;
    const unsigned biggest = br_pools.biggest, shortfalls = br_pools.shortfalls;
    const unsigned rejected = br_pools.rejected, requests = br_pools.reports;
    if (!requests || (requests == br_pools.sampled && active == br_pools.sampled_active &&
                      rejected == br_pools.sampled_rejected)) {
        nx2_spin_unlock(&br_pools.lock);
        return 0;
    }
    unsigned gap = 0, largest = active ? 0 : total;
    for (unsigned i = 0; active && i < total; ++i) {
        gap = br_pools.owners[i] ? 0 : gap + 1;
        if (gap > largest) largest = gap;
    }
    nx2_spin_unlock(&br_pools.lock);

    const int n = snprintf(out, cap,
        "[direct] render reserve (64 KiB pages): active=%u/%u peak=%u largest request=%u "
        "largest free=%u attempts=%u no space=%u rejected=%u\n",
        active, total, peak, biggest, largest, requests, shortfalls, rejected);
    if (n <= 0 || (size_t)n >= cap) return 0;
    br_pools.sampled = requests;
    br_pools.sampled_active = active;
    br_pools.sampled_rejected = rejected;
    br_pools.sample_ms = ms;
    return (size_t)n;
}

static void br_end_pool(u64 object) {
    // Called after the real finalize, so active storage is never reused early.
    nx2_spin_lock(&br_pools.lock);
    for (unsigned i = 0; i < BR_POOL_LIMIT; ++i)
        if (br_pools.live[i].object == object) br_pools.live[i] = (BrLivePool){0};
    for (unsigned i = 0; object && br_pools.active && i < br_pools.pages; ++i) {
        if (br_pools.owners[i] != object) continue;
        br_pools.owners[i] = 0;
        --br_pools.active;
    }
    nx2_spin_unlock(&br_pools.lock);
}

// Claim an entire contiguous run before calling NVN. Both pending and
// initialized pools own their pages. Adjacent released runs coalesce
// automatically, including when pools are finalized out of order.
static void *br_claim_render_storage(BrLivePool request, unsigned *report) {
    int nested = 0, duplicate = 0;
    void *storage = NULL;
    const size_t need = (request.size - 1) / BR_POOL_ALIGNMENT + 1;
    nx2_spin_lock(&br_pools.lock);
    for (unsigned i = 0; i < BR_POOL_LIMIT; ++i) {
        const BrLivePool parent = br_pools.live[i];
        if (parent.object == request.object) duplicate = 1;
        if (!parent.object || parent.device != request.device || request.base < parent.base ||
            request.size >= parent.size) continue;
        if (request.base - parent.base <= parent.size - request.size) nested = 1;
    }
    unsigned run = 0, start = br_pools.pages;
    for (unsigned i = 0; nested && !duplicate && i < br_pools.pages; ++i) {
        if (br_pools.owners[i] == request.object) duplicate = 1;
        if (start == br_pools.pages) {
            run = br_pools.owners[i] ? 0 : run + 1;
            if (run == need) start = i + 1 - run;
        }
    }
    const unsigned cleared = br_pools.initialized;
    if (!duplicate && start < br_pools.pages) {
        for (size_t i = start; i < start + need; ++i) br_pools.owners[i] = request.object;
        br_pools.active += (unsigned)need;
        storage = br_pools.storage + start * BR_POOL_ALIGNMENT;
        if (start + need > cleared) br_pools.initialized = start + (unsigned)need;
    }
    if (br_pools.active > br_pools.peak) br_pools.peak = br_pools.active;
    if (need > br_pools.biggest) br_pools.biggest = (unsigned)need;
    if (!storage && nested && !duplicate) ++br_pools.shortfalls;
    const unsigned active = br_pools.active;
    const unsigned initialized = br_pools.initialized;
    *report = ++br_pools.reports;
    nx2_spin_unlock(&br_pools.lock);
    // First fit only extends the used prefix through newly claimed pages.
    // They are exclusively ours until the retry returns. Avoid clearing the
    // whole reserve at launch or writing to previously submitted GPU pages.
    if (initialized > cleared)
        memset(br_pools.storage + cleared * BR_POOL_ALIGNMENT, 0, (initialized - cleared) * BR_POOL_ALIGNMENT);
    if (!storage && (*report <= 8 || !(*report & (*report - 1))))
        nx2_log("[direct] separate render storage skipped: %s (%u pages requested, %u active of %u)\n",
                          duplicate ? "duplicate pool" : !nested ? "no enclosing live pool" : "no contiguous space",
                          (u64)need, (u64)active, (u64)br_pools.pages);
    return storage;
}

// Inspect the original builder after the real call. Do not retain a builder
// pointer or modify it. Successful pools retain the storage the game supplied.
static u64 br_init_pool(Fn4 init, u64 object, u64 builder, u64 c, u64 d) {
    const u64 before = __atomic_load_n(&br_pools.refusal_count, __ATOMIC_ACQUIRE);
    const u64 result = init(object, builder, c, d);
    if (!br_pools.storage || !object || !builder || !real_get || !fps_device) return result;
    void *device = fps_device;
    const void *input = (const void *)builder;
    void *(*memory)(const void *) = real_get(device, "nvnMemoryPoolBuilderGetMemory");
    size_t (*size)(const void *) = real_get(device, "nvnMemoryPoolBuilderGetSize");
    void *(*get_device)(const void *) = real_get(device, "nvnMemoryPoolBuilderGetDevice");
    if (!memory || !size || !get_device || get_device(input) != device) return result;
    const BrLivePool pool = {object, (uintptr_t)memory(input), size(input), device};
    if (!pool.base || !pool.size || pool.size > UINTPTR_MAX - pool.base) return result;
    if (result & 0xff) {
        nx2_spin_lock(&br_pools.lock);
        for (unsigned i = 0; i < BR_POOL_LIMIT; ++i) {
            if (br_pools.live[i].object) continue;
            br_pools.live[i] = pool;
            break;
        }
        nx2_spin_unlock(&br_pools.lock);
        return result;
    }
    if (pool.size > BR_POOL_BYTES || ((pool.base | pool.size) & 4095) ||
        !br_pool_refused(pool, before)) return result;
    int (*flags)(const void *) = real_get(device, "nvnMemoryPoolBuilderGetFlags");
    if (!flags || flags(input) != BR_POOL_GPU_RENDER) return result;
    void (*defaults)(void *) = real_get(device, "nvnMemoryPoolBuilderSetDefaults");
    void (*set_device)(void *,void *) = real_get(device, "nvnMemoryPoolBuilderSetDevice");
    void (*set_storage)(void *,void *,size_t) = real_get(device, "nvnMemoryPoolBuilderSetStorage");
    void (*set_flags)(void *,int) = real_get(device, "nvnMemoryPoolBuilderSetFlags");
    if (!defaults || !set_device || !set_storage || !set_flags) {
        nx2_log("[direct] separate render storage skipped: builder API or device unavailable\n");
        return result;
    }
    unsigned report;
    void *storage = br_claim_render_storage(pool, &report);
    if (!storage) return result;
    _Alignas(16) u8 fresh[512] = {0};
    defaults(fresh);
    set_device(fresh, device);
    set_flags(fresh, BR_POOL_GPU_RENDER);
    set_storage(fresh, storage, pool.size);
    const u64 retry = init(object, (u64)fresh, c, d);
    if (!(retry & 0xff)) {
        br_end_pool(object);
        nx2_spin_lock(&br_pools.lock);
        const unsigned rejected = ++br_pools.rejected;
        nx2_spin_unlock(&br_pools.lock);
        if (rejected <= 8 || !(rejected & (rejected - 1)))
            nx2_log("[direct] separate render pool rejected: %u bytes\n", (u64)pool.size);
        return result;
    }
    if (report <= 8 || !(report & (report - 1)))
        nx2_log("[direct] separate render pool initialized: request %u, %u bytes\n", (u64)report, (u64)pool.size);
    return retry;
}
