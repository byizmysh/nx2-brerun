// SPDX-License-Identifier: MIT
#include <assert.h>
#include "switch1/direct_fault.h"

#define BID "0123456789ABCDEF0123456789ABCDEF"
#define META "[game] main: sample, build " BID "); 0 system calls\n[movie] host=1234\n"
#define FRAME "[direct] first frame submission returned\n"
static bool check(const char *sample,const char *id,uint64_t host,bool fault) {
    FILE *f=tmpfile();
    assert(f && fputs(sample,f)>=0);
    bool use=br_direct_retry(f,id,host,fault);
    assert(!fclose(f));
    return use;
}
int main(int argc,char **argv) {
    if (argc>1) {
        assert(argc==4);
        FILE *f=fopen(argv[1],"rb");
        unsigned long long host=0;
        assert(f && sscanf(argv[3],"%llx",&host)==1);
        assert(br_direct_retry(f,argv[2],host,true));
        assert(!br_direct_retry(f,argv[2],host,false));
        assert(!br_direct_retry(f,argv[2],host+1,true));
        assert(!fclose(f));
        puts("PASS real Direct log, same host and confirmed data abort only");
        return 0;
    }
    assert(check(META FRAME,BID,0x1234,true));
    assert(!check(META FRAME,BID,0x1234,false));
    assert(check(META BR_LIGHT_TRACE "\n" FRAME,BID,0x1234,false));
    assert(!check(META BR_LIGHT_TRACE "\n",BID,0x1234,true));
    assert(!check(META FRAME,BID,0,true));
    assert(!check(META FRAME,BID,0x1235,true));
    assert(!check(META FRAME,BID "AB",0x1234,true));
    assert(!check(META FRAME META,BID,0x1234,true));
    assert(!check(META FRAME "[media] state=read-error\n",BID,0x1234,true));
    assert(!check(META FRAME "[abort] error\n",BID,0x1234,true));
    assert(!check(META FRAME "partial",BID,0x1234,true));
    uint8_t report[]="ErrorCode\xa9" "2168-0002";
    char code[32];
    for (size_t i=0;i<19;++i) assert(!br_direct_code(report,i,sizeof report,code));
    assert(br_direct_code(report,19,sizeof report,code) && !strcmp(code,"2168-0002"));
    assert(!br_direct_code(report,100,sizeof report,code));
    report[18]='X';
    assert(!br_direct_code(report,19,sizeof report,code));
    uint8_t field[]={0xa2,'P','C',0xcf,0,0,0,1,0,0,0,4};
    for (size_t i=0;i<sizeof field;++i) assert(!br_direct_pc(field,i));
    assert(br_direct_pc(field,sizeof field)==UINT64_C(0x100000004));
    field[11]=3;
    assert(!br_direct_pc(field,sizeof field));
    puts("PASS scoped Direct retry and bounded error report fields");
}
