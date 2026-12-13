#include "layered/launch_observation.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

// Stub the platform's read-only list and report objects.
typedef unsigned Service;
typedef struct { unsigned out_num_objects; Service *out_objects; } Outputs;
static unsigned failure, opened, closed, reads, current;
static uint8_t listing[0x15e8], header[50][4096];
static uint32_t returned[50];
static int smGetService(Service *s, const char *name) {
    assert(!strcmp(name,"erpt:r"));
    if (failure == 1) return 1;
    *s = 1;
    ++opened;
    return 0;
}
static void serviceClose(Service *s) {
    assert(*s);
    *s = 0;
    ++closed;
}
static int dispatch(Service *s, unsigned cmd, Outputs outputs) {
    if (cmd==4) { assert(*s==3); return 0; }
    assert(*s==1 && cmd<=1 && outputs.out_num_objects==1);
    if (failure==(cmd?2:4)) return 1;
    *outputs.out_objects=cmd?2:3;
    ++opened;
    return 0;
}
static int dispatch_in(Service *s, const void *input, size_t size, uint8_t *list) {
    if (*s==2) {
        assert(size==4);
        if (failure==3) return 1;
        memcpy(list,listing,sizeof listing);
    } else {
        assert(*s==3 && size==20);
        if (failure==5) return 1;
        current=*(const uint8_t *)input;
        assert(current<50);
    }
    return 0;
}
static int dispatch_out(Service *s, unsigned cmd, uint32_t *got, uint8_t *head) {
    assert(*s==3 && cmd==1);
    ++reads;
    if (failure==6) return 1;
    memcpy(head,header[current],4096);
    *got=returned[current];
    return 0;
}
#define R_FAILED(rc) ((rc)!=0)
#define R_SUCCEEDED(rc) ((rc)==0)
#define serviceDispatch(s,cmd,...) dispatch(s,cmd,(Outputs){__VA_ARGS__})
#define serviceDispatchIn(s,cmd,in,...) dispatch_in(s,&in,sizeof(in),buf->list)
#define serviceDispatchOut(s,cmd,out,...) dispatch_out(s,cmd,&out,buf->header)
#include "layered/startup_reports.inc"

static void row(uint32_t idx, int64_t when, const char *value) {
    assert(idx<50);
    uint8_t *info=listing+8+idx*112;
    info[4]=(uint8_t)idx;
    memcpy(info+0x40,&when,sizeof when);
    uint32_t count=idx+1;
    memcpy(listing,&count,4);
    returned[idx]=(uint32_t)strlen(value);
    memcpy(header[idx],value,returned[idx]);
}
static char summary[128];
static int check(void) {
    opened=closed=reads=0;
    int rc=iz_read_startup_fault(summary,sizeof summary,1000,1120);
    assert(opened==closed && reads<=8);
    return rc;
}
int main(void) {
    static const char code[]="\251ErrorCode\2512002-1004";
    static const char crash[]="\331\011ErrorCode\331\0112168-0002";
    char copy[10], tiny[1];
    uint8_t data[ReportHeader];
    assert(sizeof(((StartupBuffers *)0)->list)==sizeof listing);
    for (size_t i=0;i+sizeof code-1<=sizeof data;i++) {
        memset(data,0,sizeof data);
        memcpy(data+i,code,sizeof code-1);
        assert(startup_code(data,i+sizeof code-1,copy) && !strcmp(copy,"2002-1004"));
        assert(!startup_code(data,i+sizeof code-2,copy));
    }
    assert(!startup_code(data,UINT32_MAX,copy));
    for (size_t i=0;i+19<=1024;i++) {
        memset(data,0,sizeof data);
        memcpy(data+i,"ErrorCode\2512168-0006",19);
        assert(startup_code(data,i+19,copy) && !strcmp(copy,"2168-0006"));
        assert(!startup_code(data,i+18,copy));
    }
    memset(data,0,sizeof data);
    memcpy(data,"\251ErrorCode\332\000\0112002-1004",22);
    assert(startup_code(data,22,copy) && !strcmp(copy,"2002-1004"));
    assert(!startup_code(data,21,copy));
    assert(iz_read_startup_fault(NULL,0,1,1)<0);
    assert(iz_read_startup_fault(tiny,1,0,1)<0);
    assert(iz_read_startup_fault(summary,sizeof summary,1000,999)<0);
    assert(iz_read_startup_fault(summary,sizeof summary,1000,1121)<0 && !opened);
    assert(check()==IZ_REPORT_COVERAGE && !reads && strstr(summary,"0 recent"));
    row(0,1008,code);
    for (failure=1;failure<=6;failure++) {
        int rc=check();
        if (failure<=3) assert(rc<0 && !*summary);
        else assert(rc==IZ_REPORT_COVERAGE && strstr(summary,"No readable code"));
    }
    failure=0;
    row(0,999,code);
    row(1,1121,code);
    row(2,0,code);
    assert(check()==IZ_REPORT_COVERAGE && !reads && strstr(summary,"usable time"));
    for (int i=3;i<48;i++) row(i,2000,code);
    row(48,1000,code);
    row(49,1120,crash);
    assert(check()==IZ_REPORT_CODE && reads==2);
    assert(strstr(summary,"2002-1004 (+0s)") && strstr(summary,"2168-0002 (+120s)"));
    assert(iz_read_startup_fault(tiny,sizeof tiny,1000,1120)<0 && !tiny[0] && opened==closed);
    row(0,1004,"\251ErrorCode\2512168-00x2");
    row(1,1002,"\251ErrorCode\2522168-0006x");
    row(2,1004,"\251ErrorCode\2512168-000");
    row(3,1014,crash);returned[3]=UINT32_MAX;
    assert(check()==IZ_REPORT_COVERAGE && reads==4 && !strstr(summary,"2168"));
    for (int i=0;i<50;i++) row(i,1014,i%2 ? crash : code);
    assert(check()==IZ_REPORT_CODE && reads==8 && strstr(summary,"partial"));
    memset(listing,0xff,4);
    assert(check()<0 && !*summary && !reads);
    puts("Native launch reports: code families, timestamps, short headers, failure handling and read limits passed.");
}
