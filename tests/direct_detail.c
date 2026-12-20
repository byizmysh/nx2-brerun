#include <assert.h>
#include <stdarg.h>
#include <stdint.h>
typedef uint64_t u64;
enum { InfoType_TotalMemorySize, InfoType_UsedMemorySize, InfoType_ProgramId, CUR_PROCESS_HANDLE };
#define R_FAILED(r) ((r)!=0)
static int lines, fail;
static u64 armGetSystemTick(void){return 9000000;}
static u64 armTicksToNs(u64 now){return now;}
static int svcGetInfo(u64 *out, int key, int handle, int index) {
    assert(handle==CUR_PROCESS_HANDLE && !index);
    *out = key==InfoType_TotalMemorySize ? 4096ull<<20 : 100ull<<20;
    return fail;
}
static void nx2_log(const char *text, ...){assert(text);++lines;}
#include "direct_detail.inc"
int main(void) {
    const char *file=BR_DETAIL_NAME;
    assert(br_detail_state(file)==0 && !br_detail_consume(file));
    assert(br_detail_arm(file) && !br_detail_arm(file) && br_detail_state(file)==1);
    br_detail_on=br_detail_consume(file);
    assert(br_detail_on && !br_detail_consume(file));
    br_detail_sample("Heap ready",0,0);
    fail=1; br_detail_sample("Display",0,0);
    br_detail_on=br_detail_consume(file);
    br_detail_sample("Heap ready",0,0); assert(lines==2);
    FILE *f=fopen(file,"wb"); assert(f && fputs("other",f)>=0 && !fclose(f));
    assert(br_detail_state(file)<0 && !br_detail_consume(file) && !br_detail_arm(file));
    assert(!unlink(file) && !mkdir(file,0700));
    assert(!br_detail_consume(file) && br_detail_state(file)<0);
    assert(!rmdir(file) && br_detail_arm("other") && !symlink("other",file));
    assert(!br_detail_consume(file) && !br_detail_arm(file) && br_detail_state("other")==1);
}
