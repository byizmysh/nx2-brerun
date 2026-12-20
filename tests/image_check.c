#include <assert.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "diagnostic_log.h"
#include "nup_check.h"
typedef struct { void (*work)(void *); void *context; } Thread;
typedef struct {
    Thread image_thread;
    atomic_bool image_stop, image_done;
    atomic_uint_fast64_t image_bytes, image_total;
    atomic_uint image_file, image_count;
    bool image_full;
    uint64_t image_start, image_redraw;
    char image_message[180];
    uint64_t image_title;
    char image_path[512], log_export_name[8], log_path[8];
    const char *image_error, *diagnostic_status;
    BrImageCheck image_report;
    bool image_ok, diagnostic_ok, image_busy, log_profile_retry;
    IzDiagnosticLog log;
    int log_first, log_column, dialog;
} Browser;
enum { DIALOG_GAME_LOG=1 };
typedef int Result;
#define R_SUCCEEDED(r) (!(r))
#define R_FAILED(r) ((r)!=0)
static int fail, closed;
static int threadCreate(Thread*t,void (*fn)(void*),void *p,void *base,int size,int pri,int cpu) {
    (void)base; (void)size; (void)pri; (void)cpu;
    *t=(Thread){fn,p};return fail==1;
}
static int threadStart(Thread *t) {assert(t->work); return fail==2;}
static void threadWaitForExit(Thread *t){t->work(t->context);}
static void threadClose(Thread *t){*t=(Thread){0};closed++;}
const char *br_verify_nup_data(const Nup *n,BrImageCheck *r) {(void)n;(void)r;abort();}
static bool iz_check_game_image(const char *path,bool loose,uint64_t id,BrImageCheck*r,const char **err){
    assert(!loose && !strcmp(path,"original") && id==42);
    if(r->cancelled(r->context)) return false;
    if(fail==3){*err="bad header";return false;}
    strcpy(r->text,"NUP checked"); return true;
}
#include "image_check.inc"
int main(void){
    for(fail=0;fail<5;++fail) {
        Browser b={0};closed=0;
        start_image_check(&b,"original",42,fail==4);
        if(fail==1||fail==2){assert(!b.image_busy && closed==fail-1 && b.diagnostic_status);continue;}
        assert(b.image_busy && !b.image_done);
        start_image_check(&b,"other",1,false);
        if (fail==4) {
            assert(b.image_report.verify==br_verify_nup_data && b.image_report.progress);
            assert(!image_tick(&b,1));
            b.image_report.progress(&b,4<<20,8<<20,1,2);
            assert(image_tick(&b,2000000001) && strstr(b.diagnostic_status,"50.0%") &&
                strstr(b.diagnostic_status,"2.0 MiB/s") && strstr(b.diagnostic_status,"left"));
            assert(!image_tick(&b,2000000002));
        } else assert(!b.image_report.verify && !image_tick(&b,1));
        finish_image_check(&b,fail==4);
        finish_image_check(&b,false);
        assert(!b.image_busy && b.image_done && closed==1);
        if(fail==3||fail==4)assert(!b.dialog && b.diagnostic_status && !b.log.text);
        else assert(b.dialog && b.diagnostic_ok && b.log.lines==1 && strstr(b.log.text,"checked"));
        free(b.log.text);
    }
}
