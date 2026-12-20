// SPDX-License-Identifier: GPL-2.0-only
// Compile the generated exit wrappers with a fake terminal service and real
// inaccessible pages. A bad diagnostic must not swallow a host termination.
#define _GNU_SOURCE
#include <sys/mman.h>
#include <unistd.h>
#include <stdbool.h>
#include <assert.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
typedef uint32_t Result,u32;
typedef uint64_t u64;
typedef struct { u64 addr,size; u32 perm; } MemoryInfo;
#define Perm_R 1
#define R_FAILED(rc) ((rc)!=0)
static unsigned queried,lookups,settled,delivered,lines;
static bool nested,unread;
static uintptr_t last_addr,last_size;
static u32 last_reason;
static MemoryInfo answer;
static int query_failure;
static Result svcQueryMemory(MemoryInfo *m,u32 *page,u64 at) {
    ++queried;
    assert(at==(u64)m && !*page);
    *m=answer;
    return query_failure;
}
static void nx2_where(u64 addr,const char **name,u64 *offset) {
    assert(addr && *offset==addr);
    ++lookups;
    *name="app";
}
Result __wrap_svcBreak(u32,uintptr_t,uintptr_t);
static void nx2_log(const char *format,...) {
    ++lines;
    if (strstr(format,"detail") || strstr(format,"(address %p)%s")) {
        va_list args;
        va_start(args,format);
        (void)va_arg(args,const char *);
        for (int i=0;i<3;i++) (void)va_arg(args,u64);
        (void)va_arg(args,const char *);
        for (int i=0;i<2;i++) (void)va_arg(args,u64);
        unread=!!*va_arg(args,const char *);
        va_end(args);
    }
    if (nested) {
        nested=false;
        assert(__wrap_svcBreak(88,1,4)==1234);
    }
}
static void nx2_log_settle(void) { ++settled; }
Result __real_svcBreak(u32 reason,uintptr_t address,uintptr_t size) {
    ++delivered;
    last_addr=address;last_size=size;last_reason=reason;
    return 1234;
}
#include "exit_generated.inc"

int main(void) {
    size_t size=(size_t)sysconf(_SC_PAGESIZE);
    unsigned char *p=mmap(NULL,3*size,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    assert(p!=MAP_FAILED && !mprotect(p+size,size,PROT_READ|PROT_WRITE));
    uintptr_t base=(uintptr_t)(p+size), end=base+size;
    BrExitStack area={base,size};
    uintptr_t *f=(uintptr_t *)base;
    assert(br_exit_contains(area,end-16,16) && !br_exit_contains(area,end-15,16));
    assert(!br_exit_contains(area,0,4) && !br_exit_contains(area,UINTPTR_MAX,4));
    assert(!br_exit_contains(area,base-1,4) && !br_exit_contains(area,base,SIZE_MAX));
    u32 value=0;
    assert(!br_exit_result(area,end-3,&value));
    assert(!br_exit_result(area,base-1,&value));
    assert(br_exit_result(area,end-4,&value) && !value);
    for (unsigned i=0;i<16;i++) { f[2*i]=base+16*(i+1);f[2*i+1]=i+99; }
    br_exit_trace(area);
    assert(lines==10 && lookups==10);
    f[0]=base;
    br_exit_trace(area);
    f[0]=base+8;
    br_exit_trace(area);
    f[0]=base-16;
    br_exit_trace(area);
    f[0]=end;
    br_exit_trace(area);
    assert(lines==10);
    f[0]=end-16;
    f[size/sizeof(*f)-1]=32;
    br_exit_trace(area);
    assert(lines==11);
    f[0]=base+16;f[2]=base;
    br_exit_trace(area);
    assert(lines==12);
    br_exit_trace((BrExitStack){end-8,8});
    br_exit_trace((BrExitStack){0});
    assert(lines==12);
    query_failure=1;
    assert(__wrap_svcBreak(12,end,4)==1234);
    assert(lines==13 && settled==1 && delivered==1 && unread && last_addr==end && last_size==4 && last_reason==12);
    query_failure=0;
    answer=(MemoryInfo){base,size,Perm_R};
    assert(!br_exit_stack(base).size); // separate mapping from local
    answer=(MemoryInfo){base,UINT64_MAX,Perm_R};
    assert(!br_exit_stack(base).size);
    _Alignas(16) uintptr_t current[2]={0};
    uintptr_t here=(uintptr_t)current;
    answer=(MemoryInfo){here-1048576,2097152,0};
    assert(!br_exit_stack(here).size);
    answer.perm=Perm_R;
    assert(br_exit_stack(here).size==262144);
    query_failure=1;
    nested=true;
    assert(__wrap_svcBreak(13,UINTPTR_MAX,4)==1234);
    assert(!nested && lines==14 && delivered==3 && last_reason==13 && last_addr==UINTPTR_MAX && settled==2);
    assert(__wrap_svcBreak(15,77,0)==1234 && !unread && lines==15 && delivered==4 && settled==3);
    assert(!munmap(p,size*3));
    puts("PASS guard pages, bounds, frame chain, malformed query, nested shutdown and original break arguments");
}
