// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdio.h>
#include "device_quota.h"
typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int64_t s64;
typedef struct { u64 x,y; } AccountUid;
typedef struct { u64 application_id; AccountUid uid; u64 system_save_data_id; u8 save_data_type, pad[31]; } FsSaveDataAttribute;
typedef struct {
    FsSaveDataAttribute attr;
    u64 owner_id,timestamp;
    u32 flags,pad;
    s64 data_size,journal_size;
    u8 reserved[408];
} FsSaveDataExtraData;
_Static_assert(sizeof(FsSaveDataExtraData)==512,"metadata");
enum { FsSaveDataType_Account=1, FsSaveDataType_Device=3, SAVE_OBJECTS=2,
    LENT_OBJECT=0x456000, LENT=8, SdSaveFilesystem=1 };
static unsigned lent_lock;
static u64 save_objects[SAVE_OBJECTS];
static struct { unsigned real,fs,ro,root; u64 title; } lent[LENT];
static u32 returned,status;
static u32 rd32(const void *p){u32 n;memcpy(&n,p,4);return n;}
static void wr32(void *p,u32 n){memcpy(p,&n,4);}
static void answer(u8 *m,u32 code,void *b,int n,u32 id){
    assert(!b && !n);status=code; returned=id;memset(m,0,256);
}
#define BR_SAVE_READY() 1
#include "direct_save_group.inc"
static FsSaveDataExtraData src,mask,out;
#define TITLE 0x010000000000a000ull
#define BR_SAVE_TITLE() TITLE
static int br_slot_memory(u64 at,size_t size,int write) {
    return size==sizeof src && (write ? at==(u64)&out : at==(u64)&src || at==(u64)&mask);
}
#include "direct_save_meta.inc"
u32 br_direct_sizes(const FsSaveDataAttribute *a,s64 *data,s64 *journal) {
    *data=a->save_data_type==3 ? 100 : 50;
    *journal=10;
    return 0;
}
static u32 request(u32 cmd,u32 object,u32 mount) {
    u8 m[256]={0},*d=m+16;
    wr32(m,4);wr32(m+4,12);
    d[0]=cmd==99 ? 2 : 1;
    d[1]=mount ? 1 : 0;
    d[2]=16;
    wr32(d+4,object);wr32(d+24,cmd);wr32(d+32,mount);
    status=999; returned=0;
    int r=br_group_request(m,d,d[0],object,cmd);
    if (r==1) {
        assert(cmd==2 && rd32(d+4)==LENT_OBJECT && rd32(d+24)==10);
        return 42; // failure from real storage must be observed by the caller
    }
    assert(r==3);
    return status;
}
static void descriptor(u8 *p,void *mem) {
    assert((u64)mem<=UINT32_MAX);
    wr32(p,sizeof src);
    wr32(p+4,(u32)(u64)mem);
}
static u32 meta(int cmd,int type,u64 app,int malformed) {
    u8 m[256]={0};
    unsigned sends=cmd==70 ? 2 : cmd==71, receives=cmd!=70;
    unsigned base=8+12*(sends+receives);
    u8 *d=m+32;
    wr32(m,4|(sends<<20)|(receives<<24));
    wr32(m+4,malformed==1 ? 1 : (160-base)/4);
    wr32(d,(88<<16)|1);memcpy(d+40,&app,sizeof app);d[72]=type;
    descriptor(m+8,sends ? &src : &out);
    if (sends) descriptor(m+20,cmd==70 ? &mask : &out);
    if (malformed==2) wr32(m+8,511);
    if (malformed==3) wr32(m+12,1);
    if (malformed==4) wr32(d,(87<<16)|1);
    return br_slot_extra(m,d,cmd);
}
int main(void) {
    u32 ids[BR_GROUPS];
    for (unsigned i=0;i<BR_GROUPS;i++) {
        assert(!request(1200,1,0));ids[i]=returned;
        assert(ids[i]==BR_GROUP_BASE+i);
    }
    assert(request(1200,1,0)==BR_SAVE_INVALID);
    assert(request(2,ids[0],0)==BR_SAVE_INVALID);
    assert(request(1,ids[0],LENT_OBJECT)==BR_SAVE_INVALID);
    lent[0].real=77; lent[0].fs=1;
    assert(!request(1,ids[0],LENT_OBJECT));
    assert(!request(1,ids[0],LENT_OBJECT));
    assert(request(2,ids[0],0)==42);
    lent[0].real=0;
    assert(request(2,ids[0],0)==BR_SAVE_INVALID);
    assert(!request(99,ids[0],0));
    assert(request(1,ids[0],LENT_OBJECT)==BR_SAVE_INVALID);
    assert(!request(1200,1,0) && returned==ids[0]);
    lent[0].real=77; lent[0].fs=2;
    assert(request(1,ids[0],LENT_OBJECT)==BR_SAVE_INVALID);
    br_group_guard=1;
    assert(request(1200,1,0)==BR_SAVE_INVALID);
    br_group_guard=0;
    assert(!meta(69,3,0,0) && out.data_size==100 && out.owner_id==TITLE);
    assert(!meta(69,1,TITLE,0) && out.data_size==50);
    src.flags=5;mask.flags=3;
    assert(!meta(70,3,0,0));
    assert(!meta(69,3,0,0) && out.flags==1);
    assert(!meta(69,1,0,0) && !out.flags);
    assert(!meta(71,3,0,0) && out.flags==1 && !out.owner_id);
    assert(meta(70,3,0x040000000000f000ull,0)==0x7d402);
    assert(meta(69,2,0,0)==0x7d402);
    for (int cmd=69;cmd<=71;cmd++) for(int i=1;i<=4;i++) assert(meta(cmd,3,0,i)==BR_SAVE_INVALID);
    puts("PASS independent metadata, masks, foreign titles, unavailable buffers, SD flush, closed and busy groups");
}
