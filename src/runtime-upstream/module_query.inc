// nx2-flow 0.7.1, 0a27f3aeaf: a whole-module game's SDK must not parse the
// homebrew loader's NRO header as if it were one of the game's module headers.
static u64 iz_host_code_end;
static int iz_query_game_memory(u64 *r) {
    if (!nx2_whole) return 0;
    extern char _start[];
    const u64 base = (u64)_start;
    u64 end = __atomic_load_n(&iz_host_code_end, __ATOMIC_ACQUIRE);
    if (!end) {
        u64 at = base;
        bool complete = true;
        for (unsigned i = 0; i < 8; ++i) {
            MemoryInfo part = {0};
            u32 page = 0;
            if (R_FAILED(svcQueryMemory(&part, &page, at)) || part.addr > at ||
                !part.size || part.addr > UINT64_MAX - part.size || part.addr + part.size <= at) {
                complete = false;
                break;
            }
            const u32 type = part.type & 0xffu;
            if (type != MemType_CodeStatic && type != MemType_ModuleCodeStatic) break;
            at = part.addr + part.size;
        }
        end = at;
        // A transient query failure must not permanently cache an incomplete range.
        if (complete && end > base) __atomic_store_n(&iz_host_code_end, end, __ATOMIC_RELEASE);
    }
    MemoryInfo info = {0};
    u32 page = 0;
    const Result result = svcQueryMemory(&info, &page, r[2]);
    if (R_SUCCEEDED(result)) {
        const u32 type = info.type & 0xffu;
        if (type == MemType_CodeStatic || (type == MemType_ModuleCodeStatic && info.addr >= base && info.addr < end))
            info.type = (info.type & ~0xffu) | MemType_Normal;
        if (r[0]) *(MemoryInfo *)r[0] = info;
    }
    r[0] = result;
    r[1] = page;
    return 1;
}
