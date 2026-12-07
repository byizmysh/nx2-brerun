// Main-thread stack policy adapted from nx2-flow 0.7.1 (b2bf2ba881).
// Failure to provide a required larger stack stops launch; it never silently
// continues with a stack already known to be too small.
#include <stdlib.h>
#include <stdint.h>
typedef struct {
    void *backing;
    u64 address, size, host_available;
    Result result;
    const char *error;
} IzRuntimeStack;

static bool iz_runtime_stack_release(IzRuntimeStack *stack) {
    if (stack->address && R_FAILED(svcUnmapMemory((void *)stack->address, stack->backing, stack->size))) return false;
    free(stack->backing);
    stack->backing = NULL;
    stack->address = stack->size = 0;
    return true;
}

static bool iz_runtime_stack_prepare(unsigned requested, u64 current_sp, IzRuntimeStack *stack) {
    *stack = (IzRuntimeStack){0};
    if (!requested) return true;
    if (requested < 0x4000 || requested > IZ_GAME_STACK_MAX) {
        stack->error = "The game requests an unsupported main-thread stack size.";
        return false;
    }
    MemoryInfo current = {0};
    u32 page = 0;
    stack->result = svcQueryMemory(&current, &page, current_sp);
    if (R_FAILED(stack->result) || !current.size || current.addr > current_sp ||
        current_sp - current.addr >= current.size) {
        stack->error = "Could not determine the current main-thread stack size.";
        return false;
    }
    // The game inherits this SP. Only the bytes below it can hold new frames.
    stack->host_available = current_sp - current.addr;
    const u64 need = ((u64)requested + 0x10000 + 0xfff) & ~UINT64_C(0xfff);
    if (stack->host_available >= need) return true;
    u64 base = 0, span = 0;
    stack->result = svcGetInfo(&base, InfoType_StackRegionAddress, CUR_PROCESS_HANDLE, 0);
    if (R_SUCCEEDED(stack->result))
        stack->result = svcGetInfo(&span, InfoType_StackRegionSize, CUR_PROCESS_HANDLE, 0);
    stack->error = "No suitable address range is available for the game's main-thread stack.";
    if (R_FAILED(stack->result) || base > UINT64_MAX - span || span < need + 0x20000) return false;
    const u64 end = base + span;
    u64 address = 0;
    for (u64 at = base, steps = 0; at < end && steps < 4096; ++steps) {
        MemoryInfo region = {0};
        stack->result = svcQueryMemory(&region, &page, at);
        if (R_FAILED(stack->result) || region.addr > at || !region.size ||
            region.addr > UINT64_MAX - region.size || region.addr + region.size <= at) return false;
        const u64 hi = region.addr + region.size < end ? region.addr + region.size : end;
        // The entire guarded stack must fit inside one unmapped interval.
        const u64 guard = 0x10000;
        if ((region.type & 0xffu) == MemType_Unmapped && hi - at >= guard + need + guard) {
            const u64 aligned = (at + guard + guard - 1) & ~(guard - 1);
            if (hi - aligned >= need + guard) { address = aligned; break; }
        }
        at = region.addr + region.size;
    }
    if (!address) return false;
    stack->error = "Not enough memory for the game's main-thread stack.";
    stack->backing = aligned_alloc(0x1000, (size_t)need);
    if (!stack->backing) return false;
    memset(stack->backing, 0, (size_t)need);
    stack->result = svcMapMemory((void *)address, stack->backing, need);
    if (R_FAILED(stack->result)) {
        free(stack->backing);
        stack->backing = NULL;
        stack->error = "The system could not map the game's main-thread stack.";
        return false;
    }
    stack->address = address;
    stack->size = need;
    stack->error = NULL;
    return true;
}

void iz_stack_enter(u64 top, u32 main_thread) __attribute__((noreturn));
