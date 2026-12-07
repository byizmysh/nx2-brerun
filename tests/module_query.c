#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint64_t u64;
typedef uint32_t u32, Result;
typedef struct { u64 addr, size; u32 type, attr, perm, ipc_refcount; } MemoryInfo;
enum { MemType_CodeStatic = 3, MemType_ModuleCodeStatic = 8, MemType_Normal = 5 };
#define R_FAILED(r) ((r) != 0)
#define R_SUCCEEDED(r) ((r) == 0)
static char host_start[0x3000];
static int nx2_whole = 1;
static unsigned queries, scan_fault;
static Result query_error;
static MemoryInfo given;
static const u64 requested = 0x1234;
static Result svcQueryMemory(MemoryInfo *out, u32 *page, u64 address) {
    ++queries;
    if (address == requested) {
        if (query_error) return query_error;
        *out = given; *page = 23; return 0;
    }
    const u64 base = (u64)host_start;
    assert(address >= base && address <= base + sizeof host_start);
    if (scan_fault == 1) return 7;
    if (scan_fault == 2) { *out = (MemoryInfo){.addr = address}; return 0; }
    if (scan_fault == 3) { *out = (MemoryInfo){.addr = address, .size = UINT64_MAX}; return 0; }
    *out = (MemoryInfo){.addr=address, .size=4096,
                        .type=address < base + 8192 ? MemType_ModuleCodeStatic : MemType_Normal};
    return 0;
}
#define _start host_start
#include "module_query.inc"
#undef _start
int main(void) {
    MemoryInfo out;
    u64 r[8] = {(u64)&out, 0, requested};
    nx2_whole = 0;
    assert(!iz_query_game_memory(r) && !queries && r[0] == (u64)&out);
    nx2_whole = 1;
    for (unsigned type = 0; type < 12; ++type) {
        for (unsigned own = 0; own < 2; ++own) {
            given = (MemoryInfo){.addr=own ? (u64)host_start : 0x10000, .size=4096,
                                  .type=type | 0x10000, .attr=17, .perm=5, .ipc_refcount=3};
            MemoryInfo expected = given;
            if (type == MemType_CodeStatic || (own && type == MemType_ModuleCodeStatic))
                expected.type = MemType_Normal | 0x10000;
            r[0] = (u64)&out;
            assert(iz_query_game_memory(r) && !r[0] && r[1] == 23);
            assert(!memcmp(&out, &expected, sizeof out));
        }
    }
    assert(iz_host_code_end == (u64)host_start + 8192);
    for (scan_fault = 1; scan_fault <= 3; ++scan_fault) {
        iz_host_code_end = 0;
        r[0] = (u64)&out;
        assert(iz_query_game_memory(r) && !iz_host_code_end);
    }
    scan_fault = 0; r[0] = (u64)&out;
    assert(iz_query_game_memory(r) && iz_host_code_end);
    MemoryInfo before = out;
    query_error = 123; r[0] = (u64)&out;
    assert(iz_query_game_memory(r) && r[0] == 123 && !memcmp(&out, &before, sizeof out));
    query_error = 0; r[0] = 0;
    assert(iz_query_game_memory(r) && !r[0]);
    puts("Module queries: whole/relinked modes, host/game regions, unchanged attributes, kernel errors and transient scan retry passed.");
}
