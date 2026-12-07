#include "game_memory.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint64_t u64;
typedef uint32_t u32, Result;
typedef struct { u64 addr, size; u32 type; } MemoryInfo;
enum { InfoType_StackRegionAddress, InfoType_StackRegionSize, CUR_PROCESS_HANDLE, MemType_Unmapped = 0 };
#define R_FAILED(r) ((r) != 0)
#define R_SUCCEEDED(r) ((r) == 0)
enum { OK, HOST_QUERY, INFO_ADDRESS, INFO_SIZE, REGION_QUERY, NO_PROGRESS, OVERFLOW,
       OCCUPIED, TOO_SMALL, ALLOC_FAIL, MAP_FAIL, UNMAP_FAIL, SKIP_OCCUPIED };
static unsigned scenario, queries, maps, unmaps, allocations, frees;
static u64 host_size = 1u << 20;
static u64 current_sp = 0x80010000;
static const u64 host_base = 0x80000000, region_base = 0x90000000, region_size = 32u << 20;
static void *owned;
static Result svcQueryMemory(MemoryInfo *out, u32 *page, u64 address) {
    ++queries; *page = 0;
    if (address == current_sp) {
        if (scenario == HOST_QUERY) return 7;
        *out = (MemoryInfo){host_base, host_size, 1};
        return 0;
    }
    if (scenario == REGION_QUERY) return 9;
    if (scenario == NO_PROGRESS) { *out = (MemoryInfo){address, 0, 0}; return 0; }
    if (scenario == SKIP_OCCUPIED) {
        if (address < region_base + 0x20000) *out = (MemoryInfo){region_base, 0x20000, 1};
        else *out = (MemoryInfo){region_base + 0x20000, region_size - 0x20000, 0};
        return 0;
    }
    *out = (MemoryInfo){region_base, region_size, scenario == OCCUPIED ? 1u : 0u};
    return 0;
}
static Result svcGetInfo(u64 *out, unsigned what, unsigned handle, u64 sub) {
    assert(handle == CUR_PROCESS_HANDLE && !sub);
    if (what == InfoType_StackRegionAddress) {
        if (scenario == INFO_ADDRESS) return 10;
        *out = scenario == OVERFLOW ? UINT64_MAX - 100 : region_base;
    } else {
        assert(what == InfoType_StackRegionSize);
        if (scenario == INFO_SIZE) return 11;
        *out = scenario == TOO_SMALL ? 0x1000 : region_size;
    }
    return 0;
}
static void *allocate(size_t alignment, size_t size) {
    ++allocations;
    assert(!owned && alignment == 4096 && !(size % alignment));
    if (scenario == ALLOC_FAIL) return NULL;
    owned = aligned_alloc(alignment, size);
    assert(owned);
    return owned;
}
static void release(void *p) {
    if (p) { assert(p == owned); owned = NULL; ++frees; }
    free(p);
}
static Result svcMapMemory(void *to, void *from, u64 bytes) {
    ++maps;
    assert(from == owned && bytes == (2u << 20) + 0x10000);
    assert((u64)to >= region_base + 0x10000 && !((u64)to & 0xffff));
    assert((u64)to + bytes + 0x10000 <= region_base + region_size);
    if (scenario == SKIP_OCCUPIED) assert((u64)to >= region_base + 0x20000 + 0x10000);
    for (u64 i = 0; i < bytes; ++i) assert(!((unsigned char *)from)[i]);
    return scenario == MAP_FAIL ? 12 : 0;
}
static Result svcUnmapMemory(void *to, void *from, u64 bytes) {
    ++unmaps;
    assert(to && from == owned && bytes);
    return scenario == UNMAP_FAIL ? 13 : 0;
}
#define aligned_alloc allocate
#define free release
#include "game_stack.inc"
#undef aligned_alloc
#undef free

int main(void) {
    unsigned char header[0x80] = {0};
    assert(!iz_npdm_stack_bytes(NULL, 0) && !iz_npdm_stack_bytes(header, sizeof header));
    memcpy(header, "META", 4);
    const uint32_t values[] = {0, 0x3fff, 0x4000, 0x4001, 2u << 20, 16u << 20, (16u << 20) + 1, UINT32_MAX};
    const unsigned expected[] = {0, 0, 0x4000, 0x5000, 2u << 20, 16u << 20, (16u << 20) + 1, UINT32_MAX};
    for (unsigned i = 0; i < sizeof values / sizeof *values; ++i) {
        memcpy(header + 0x1c, &values[i], 4);
        assert(iz_npdm_stack_bytes(header, sizeof header) == expected[i]);
        assert(!iz_npdm_stack_bytes(header, 0x1f));
    }
    IzRuntimeStack stack;
    assert(iz_runtime_stack_prepare(0, current_sp, &stack) && !queries && !stack.address);
    // Explicit, unsupported metadata must reach the launch error before any mappings.
    const uint32_t oversized[] = {(16u << 20) + 1, UINT32_MAX};
    for (unsigned i = 0; i < sizeof oversized / sizeof *oversized; ++i) {
        memcpy(header + 0x1c, &oversized[i], 4);
        assert(!iz_runtime_stack_prepare(iz_npdm_stack_bytes(header, sizeof header), current_sp, &stack));
        assert(stack.error && !queries && !stack.backing && !stack.address);
    }
    host_size = 4u << 20;
    const u64 needed = (2u << 20) + 0x10000;
    current_sp = host_base + needed;
    assert(iz_runtime_stack_prepare(2u << 20, current_sp, &stack) && !allocations && !stack.address);
    // Same four-MiB mapping, but a deeper caller now leaves too little room below SP.
    current_sp -= 16;
    assert(iz_runtime_stack_prepare(2u << 20, current_sp, &stack) && stack.address);
    assert(iz_runtime_stack_release(&stack));
    current_sp = host_base + 0x10000;
    host_size = 1u << 20;
    for (scenario = HOST_QUERY; scenario <= MAP_FAIL; ++scenario) {
        assert(!iz_runtime_stack_prepare(2u << 20, current_sp, &stack));
        assert(stack.error && !stack.address && !owned && !stack.backing);
        assert(iz_runtime_stack_release(&stack));
    }
    for (scenario = OK; scenario <= SKIP_OCCUPIED; scenario += SKIP_OCCUPIED) {
        assert(iz_runtime_stack_prepare(2u << 20, current_sp, &stack));
        assert(stack.address && stack.backing && stack.size == (2u << 20) + 0x10000);
        assert(iz_runtime_stack_release(&stack) && !stack.address && !owned);
        assert(iz_runtime_stack_release(&stack));
    }
    scenario = UNMAP_FAIL;
    assert(iz_runtime_stack_prepare(2u << 20, current_sp, &stack));
    const unsigned freed = frees;
    assert(!iz_runtime_stack_release(&stack) && owned && frees == freed);
    scenario = OK;
    assert(iz_runtime_stack_release(&stack) && !owned && frees == freed + 1);
    puts("Game stack: metadata bounds, automatic sizing, retained host stack, query/range/allocation/map failures and cleanup passed.");
}
