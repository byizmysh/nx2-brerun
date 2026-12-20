// SPDX-License-Identifier: MIT
// Both Direct engines share the exit reporter. Reporting is best-effort:
// never follow a frame into another mapping or wait for a competing exit.
#include <stdint.h>
#include <stdbool.h>

typedef struct { uintptr_t start, size; } BrExitStack;

static bool br_exit_contains(BrExitStack area,uintptr_t at,uintptr_t size) {
    return at && size && size<=area.size && at>=area.start && at-area.start<=area.size-size;
}

static BrExitStack br_exit_stack(uintptr_t current) {
    MemoryInfo info={0};
    u32 page=0;
    const uintptr_t local=(uintptr_t)&info;
    if (!current || (current&15) || R_FAILED(svcQueryMemory(&info,&page,local)) ||
        !(info.perm&Perm_R) || !info.addr || info.size>UINTPTR_MAX-info.addr)
        return (BrExitStack){0};
    BrExitStack area={info.addr,info.size};
    if (!br_exit_contains(area,local,sizeof info) || !br_exit_contains(area,current,2*sizeof(uintptr_t)))
        return (BrExitStack){0};
    uintptr_t remaining=area.size-(current-area.start);
    // Custom stacks may be part of a larger allocation. Only keep nearby
    // callers above our own frame on this descending stack.
    return (BrExitStack){current,remaining>262144 ? 262144 : remaining};
}

static void br_exit_trace(BrExitStack area) {
    uintptr_t frame=area.start;
    for (unsigned i=0;i<10;i++) {
        uintptr_t next,caller;
        if ((frame&15) || !br_exit_contains(area,frame,2*sizeof(uintptr_t))) break;
        __builtin_memcpy(&next,(const void *)frame,sizeof next);
        if (next<=frame || (next&15) || !br_exit_contains(area,next,2*sizeof(uintptr_t))) break;
        __builtin_memcpy(&caller,(const void *)(next+sizeof next),sizeof caller);
        if (!caller) break;
        const char *name="?";
        u64 offset=caller;
        nx2_where(caller,&name,&offset);
        nx2_log("[host]   called from %s+%x (address %p)\n",name,offset,(u64)caller);
        frame=next;
    }
}

static bool br_exit_result(BrExitStack area,uintptr_t address,u32 *value) {
    if (!br_exit_contains(area,address,sizeof *value)) return false;
    __builtin_memcpy(value,(const void *)address,sizeof *value);
    return true;
}

static __attribute__((noinline)) void said(const char *what,u64 a,u64 b,u64 c,void *from) {
    static unsigned reporting;
    if (__atomic_exchange_n(&reporting,1,__ATOMIC_ACQUIRE)) return;
    const BrExitStack stack=br_exit_stack((uintptr_t)__builtin_frame_address(0));
    const char *name="?";
    u64 offset=(u64)from;
    nx2_where((u64)from,&name,&offset);
    // Only the break wrapper supplies a nonzero third argument. A result
    // outside this thread's stack is an address, not a confirmed error code.
    bool unread=false;
    if (c==sizeof(u32)) {
        u32 value;
        if (br_exit_result(stack,b,&value)) b=value;
        else unread=true;
    }
    nx2_log("[host] %s (%x, %x, %x), called from %s+%x (address %p)%s\n",
            what,a,b,c,name,offset,(u64)from,unread ? " [detail address only]" : "");
    br_exit_trace(stack);
    nx2_log_settle();
    __atomic_store_n(&reporting,0,__ATOMIC_RELEASE);
}
