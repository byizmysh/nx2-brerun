// SPDX-License-Identifier: GPL-2.0-only
#include "direct_detail.h"
#ifdef BR_RECORD_HEAP
#include "loader_memory.h"
#endif

// At most four lines, only inside the launcher. No tracing, frame dumps,
// account identifiers, synchronous log waits or change to the debug flag.
static bool br_detail_on;
static u64 br_detail_begin;
static void br_detail_sample(const char *stage, u64 room, u64 returned) {
#ifdef BR_HEAP_METRICS
    br_loader_sample();
    if (br_loader_heap.samples && !strcmp(stage, "Display handoff")) {
        nx2_log("[loader] allocator %u KiB, peak sampled %u KiB, minimum free %u KiB (%u samples)\n",
                br_loader_heap.total >> 10, (br_loader_heap.total - br_loader_heap.least_free) >> 10,
                br_loader_heap.least_free >> 10, (u64)br_loader_heap.samples);
    }
#endif
    if (!br_detail_on) return;
    u64 total=0, used=0, host=0;
    u64 ms=armTicksToNs(armGetSystemTick()-br_detail_begin)/1000000;
    if (R_FAILED(svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0)) ||
        R_FAILED(svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0)) || used>total) {
        nx2_log("[startup] %s +%u ms | process memory unavailable\n",stage,ms);
        return;
    }
    if (R_FAILED(svcGetInfo(&host,InfoType_ProgramId,CUR_PROCESS_HANDLE,0))) host=0;
    nx2_log("[startup] %s +%u ms | host %x | process %u/%u MiB, free %u MiB | loader heap %u MiB, returned %u MiB\n",
            stage,ms,host,used>>20,total>>20,(total-used)>>20,room>>20,returned>>20);
}
