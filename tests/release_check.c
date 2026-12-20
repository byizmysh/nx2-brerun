#include "release_check.h"
#include <assert.h>
typedef unsigned long long u64;
typedef int Thread;
typedef int Result;
#define HidNpadButton_B 1
#define HidNpadButton_Y 2
#define IZ_NUP_VERSION "1.1-50"
#define R_FAILED(x) ((x)!=0)
#define R_SUCCEEDED(x) ((x)==0)
#define HidNpadButton_A 4
static const u64 grid_up=8, grid_down=16;
#include "release_ui.h"
bool br_release_newer(const char *candidate,const char *current) { return strcmp(candidate,current)>0; }
void br_update_online(void *arg) { (void)arg; assert(false); }
void br_update_local(void *arg) { (void)arg; assert(false); }
static int owners,open_handles,fail;
static bool iz_network_acquire(void) { if (fail==1) return false; ++owners; return true; }
static void iz_network_release(void) { assert(owners); --owners; }
static int threadCreate(Thread *t,void (*fn)(void*),void *arg,void *stack,size_t bytes,int prio,int cpu) {
    (void)t;(void)fn;(void)arg;(void)stack;(void)bytes;(void)prio;(void)cpu;
    if (fail==2) return -1;
    ++open_handles;
    return 0;
}
static int threadStart(Thread *t) { (void)t; return fail==3 ? -1 : 0; }
static void threadWaitForExit(Thread *t) { (void)t; assert(atomic_load(&release_ui.request.cancel)); }
static void threadClose(Thread *t) { (void)t; assert(open_handles); --open_handles; }
#include "release_input.inc"
int main(void) {
    char tag[24];
    assert(br_release_tag(tag,302,BR_RELEASE_ROOT "tag/v1.1") && !strcmp(tag,"1.1"));
    assert(br_release_tag(tag,307,BR_RELEASE_ROOT "tag/v1.0.1") && !strcmp(tag,"1.0.1"));
    assert(!br_release_tag(tag,200,BR_RELEASE_ROOT "tag/v1.1"));
    assert(!br_release_tag(tag,302,NULL));
    assert(!br_release_tag(tag,302,"https://other.invalid/nx2-brerun/releases/tag/v2.0"));
    const char *bad[]={"","1","1.","1..3","1.2.3.4","../1.0","1.0-rc","1.1234567","1.0?next=1","1.0\n"};
    for (unsigned i=0;i<sizeof bad/sizeof *bad;i++) {
        char url[128];
        snprintf(url,sizeof url,BR_RELEASE_ROOT "tag/v%s",bad[i]);
        assert(!br_release_tag(tag,302,url) && !tag[0]);
    }
    #define press(k) release_input(k, BR_ACTIVE_NRO, false)
    assert(!press(0) && !press(3) && !owners);
    assert(press(HidNpadButton_Y) && !owners && release_ui.opened);
    for (fail=1;fail<=3;fail++) {
        assert(press(HidNpadButton_A));
        assert(!owners && !open_handles && !release_ui.running);
    }
    fail=0;
    for (int i=0;i<4;i++) {
        assert(press(HidNpadButton_A) && owners==1 && open_handles==1);
        assert(!press(HidNpadButton_A) && owners==1);
        if (i==3) finish_release();
        else {
            if (i==1) assert(press(HidNpadButton_B));
            if (i==2) release_ui.request.failure="Offline";
            strcpy(release_ui.request.tag,"1.2.0");
            atomic_store(&release_ui.request.finished,true);
            assert(press(0));
            if (!i) assert(strstr(release_ui.message,"1.2.0"));
            if (i==1) assert(!strcmp(release_ui.message,"Canceled."));
            if (i==2) assert(!strcmp(release_ui.message,"Offline"));
        }
        finish_release();
        assert(!owners && !open_handles && !release_ui.running);
    }
    assert(press(grid_up) && release_ui.row==2);
    assert(press(HidNpadButton_A) && owners==1 && release_ui.request.task==BR_PREVIEW);
    release_ui.request.offer.bytes=100000;
    atomic_store(&release_ui.request.finished,true);
    assert(press(0) && !owners && release_ui.confirm);
    assert(release_input(HidNpadButton_A,BR_ACTIVE_NRO,true) && !owners && !open_handles);
    assert(press(HidNpadButton_A) && owners && release_ui.request.task==BR_PREVIEW);
    atomic_store(&release_ui.request.finished,true);
    assert(press(0) && release_ui.confirm);
    assert(press(HidNpadButton_A) && owners && release_ui.request.task==BR_FETCH);
    assert(press(HidNpadButton_B));
    atomic_store(&release_ui.request.finished,true);
    assert(press(0) && !owners && !open_handles && !release_ui.confirm);
    assert(press(grid_up) && release_ui.row==1);
    assert(release_input(HidNpadButton_A,"sdmc:/another.nro",false) && !open_handles);
    assert(release_input(HidNpadButton_A,BR_ACTIVE_NRO,true) && !open_handles);
    for (int i=0;i<2;++i) {
        assert(press(HidNpadButton_A) && !owners && open_handles==1 && release_ui.request.task==BR_INSPECT);
        atomic_store(&release_ui.request.finished,true);
        assert(press(HidNpadButton_A) && release_ui.confirm && !open_handles);
        if (!i) assert(press(HidNpadButton_B) && !release_ui.confirm && release_ui.opened);
    }
    assert(press(HidNpadButton_A) && release_ui.request.task==BR_INSTALL && open_handles==1);
    atomic_store(&release_ui.request.phase,BR_SWITCHING);
    assert(press(HidNpadButton_B) && !atomic_load(&release_ui.request.cancel));
    atomic_store(&release_ui.request.phase,BR_COMMITTED);
    atomic_store(&release_ui.request.finished,true);
    assert(press(0) && release_ui.installed && !open_handles && !owners);
    assert(press(HidNpadButton_B) && !release_ui.opened);
    puts("PASS stable check, SD preview, confirmation, cancel, pending recovery and balanced ownership");
}
