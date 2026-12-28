#include "kaihen_status.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
typedef uint64_t u64;
enum { DIALOG_DIAGNOSTICS, DIALOG_KAIHEN };
enum { HidNpadButton_B=1,HidNpadButton_X=2,HidNpadButton_Y=4,HidNpadButton_R=8,HidNpadButton_L=16,
       HidNpadButton_Down=32,HidNpadButton_Up=64,HidNpadButton_StickLDown=128,HidNpadButton_StickLUp=256 };
typedef struct {
    struct { IzPathHost paths_grant; } layered;
    int dialog;
    const char *diagnostic_status;
    bool diagnostic_ok;
} Browser;
static atomic_bool stall, entered;
static atomic_int library_reads;
static pthread_t ui;
static bool fail,offline;
void lfs_support(LfsSupport *out) {
    assert(!pthread_equal(ui,pthread_self()));
    atomic_store(&entered,true);
    while (atomic_load(&stall)) usleep(500);
    *out=offline?(LfsSupport){.phase=-1}:
        (LfsSupport){.answered=1,.protocol=14,.phase=10,.usable=1,.ready_host_pid=210};
}
int __real_open(const char *,int,...);
FILE *__real_fopen(const char *,const char *);
static void check_read(const char *path) {
    assert(!pthread_equal(ui,pthread_self()) && !strstr(path,".nso"));
    if (strstr(path,"kaihen/lib/")) ++library_reads;
}
int __wrap_open(const char *path,int flags,...) {
    check_read(path);
    return __real_open(path,flags);
}
FILE *__wrap_fopen(const char *path,const char *mode) {
    assert(!strcmp(mode,"rb"));
    check_read(path);
    return __real_fopen(path,mode);
}
typedef struct { pthread_t tid; void (*read)(void*); void *arg; } Thread;
typedef int Result;
#define R_SUCCEEDED(c) ((c)==0)
#define R_FAILED(c) ((c)!=0)
static void *run(void *arg) { Thread *t=arg; t->read(t->arg); return NULL; }
static int threadCreate(Thread *t,void (*fn)(void*),void *p,void *s,int n,int priority,int core) {
    (void)s;(void)n;(void)priority;(void)core;
    t->read=fn;t->arg=p;return fail;
}
static int threadStart(Thread *t) { return pthread_create(&t->tid,NULL,run,t); }
static void threadWaitForExit(Thread *t) { assert(!pthread_join(t->tid,NULL)); }
static void threadClose(Thread *t) { (void)t; }
#include "state.inc"
#include "kaihen_worker.inc"
static void ready(void) {
    for (int i=0;i<3000 && hen_page.running;++i) { poll_hen_check(); usleep(500); }
    assert(!hen_page.running);
}
int main(int argc,char **argv) {
    (void)argv;
    ui=pthread_self();
    Browser b={.layered.paths_grant={210,14}};
    BrHenReport *r=&hen_page.report;
    if (argc>1) {
        start_hen_check(&b,true); ready();
        assert(r->manifest_error && !r->checked && !r->libraries && !library_reads && r->live.answered);
        return 0;
    }
    fail=true; open_hen_status(&b); assert(hen_page.failed && !hen_page.running);
    fail=false; stall=true;
    assert(hen_input(&b,HidNpadButton_Y));
    while (!entered) usleep(500);
    assert(hen_page.running && !poll_hen_check() && !hen_input(&b,HidNpadButton_X));
    assert(hen_input(&b,HidNpadButton_B) && b.dialog==DIALOG_DIAGNOSTICS);
    stall=false; ready(); assert(!hen_page.loaded);
    open_hen_status(&b); ready();
    assert(hen_page.loaded && !library_reads && r->live.confirmed_paths && r->live.protocol==14);
    assert(!strcmp(r->version,"20261219.1") && strstr(r->components,"ouncevk 20261123.1-1"));
    assert(r->libraries==8 && !r->checked && !r->manifest_error);
    assert(r->plugins==5 && !strcmp(r->plugin[0].name,"Example"));
    assert(strstr(r->plugin[0].settings,"off") && strstr(r->plugin[0].settings,"Restart required"));
    assert(strstr(r->plugin[1].settings,"on") && strstr(r->plugin[2].settings,"Legacy"));
    assert(strstr(r->plugin[3].settings,"Check") && strstr(r->plugin[4].settings,"No toolbox"));
    assert(hen_input(&b,HidNpadButton_R) && hen_page.page==1 && !hen_input(&b,HidNpadButton_R));
    assert(hen_input(&b,HidNpadButton_L) && !hen_page.page);
    assert(hen_input(&b,HidNpadButton_R) && hen_page.page==1);
    assert(hen_input(&b,HidNpadButton_X)); ready();
    assert(hen_page.page==1);
    // A smaller result set still needs a valid page on refresh.
    assert(!unlink("sdmc:/kaihen/plugins/Misc.nso"));
    assert(library_reads==6 && r->checked && r->matches==5);
    assert(r->lib[0].check==BR_HEN_OK && r->lib[1].check==BR_HEN_MISSING);
    assert(r->lib[2].check==BR_HEN_SIZE && r->lib[3].check==BR_HEN_DIGEST);
    offline=true; assert(hen_input(&b,HidNpadButton_Y)); ready();
    assert(!hen_page.page && r->plugins==4);
    assert(library_reads==6 && !r->checked && !r->live.answered && !r->live.confirmed_paths);
    assert(b.layered.paths_grant.pid==210);
    assert(hen_input(&b,HidNpadButton_B) && b.dialog==DIALOG_DIAGNOSTICS);
}
