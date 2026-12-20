// SPDX-License-Identifier: GPL-2.0-only
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "menu.h"

typedef struct {
    BrOwner owner;
    pthread_t main, worker;
    atomic_bool stop, writing, allow_write, written, joined;
    atomic_uint requests;
    unsigned *memory, fail_on, scheduled, released;
    bool fence;
    FILE *save;
} Run;

static void *game(void *ctx) {
    Run *r=ctx;
    r->memory[0]=42;
    atomic_store(&r->writing,true);
    while (!atomic_load(&r->allow_write)) sched_yield();
    assert(fwrite(r->memory,sizeof(unsigned),1,r->save)==1);
    assert(fflush(r->save)==0 && fsync(fileno(r->save))==0);
    atomic_store(&r->written,true);
    while (!atomic_load(&r->stop)) sched_yield();
    assert(r->memory[0]==42);
    return NULL;
}
static void *request(void *ctx) {
    Run *r=ctx;
    if (br_request_return(&r->owner)) atomic_fetch_add(&r->requests,1);
    return NULL;
}
static bool fail(Run *r, BrPhase phase) {
    assert(pthread_equal(pthread_self(),r->main));
    assert(atomic_load(&r->owner.phase)==(int)phase);
    return r->fail_on==(unsigned)phase;
}
static BrProgress save(void *ctx) {
    Run *r=ctx;
    if (fail(r,BR_SAVING)) return BR_FAILED;
    return atomic_load(&r->written)?BR_DONE:BR_WAIT;
}
static BrProgress join(void *ctx) {
    Run *r=ctx;
    assert(atomic_load(&r->written));
    if (fail(r,BR_JOINING)) return BR_FAILED;
    assert(!atomic_exchange(&r->stop,true));
    assert(!pthread_join(r->worker,NULL));
    atomic_store(&r->joined,true);
    return BR_DONE;
}
static BrProgress drain(void *ctx) {
    Run *r=ctx;
    assert(atomic_load(&r->joined));
    if (fail(r,BR_DRAINING)) return BR_FAILED;
    return r->fence?BR_DONE:BR_WAIT;
}
static BrProgress release(void *ctx) {
    Run *r=ctx;
    assert(r->fence && atomic_load(&r->joined) && r->memory);
    if (fail(r,BR_RELEASING)) return BR_FAILED;
    assert(!r->released++);
    free(r->memory);
    r->memory=NULL;
    return BR_DONE;
}
static BrProgress next(void *ctx) {
    Run *r=ctx;
    assert(!r->memory && r->released==1 && !r->scheduled);
    if (fail(r,BR_HANDOFF)) return BR_FAILED;
    ++r->scheduled;
    return BR_DONE;
}
static void input(BrExitMenu *menu, BrOwner *owner, char c) {
    br_exit_input(menu,owner,c=='+'||c=='*',c=='-'||c=='*',c=='D',c=='A',c=='B');
}
static void test(unsigned failure, bool race) {
    Run r={.main=pthread_self(),.memory=calloc(1,sizeof(unsigned)),.fail_on=failure,.save=tmpfile()};
    assert(r.memory && r.save);
    const BrStopOps ops={save,join,drain,release,next};
    BrExitMenu menu={0};
    assert(!br_owner_init(&r.owner,ops,&r,false));
    assert(!br_request_return(&r.owner));
    input(&menu,&r.owner,'*');
    assert(menu.choice==BR_GAME);
    assert(!br_owner_init(&r.owner,(BrStopOps){.next_nro=next},&r,true));
    assert(!br_request_return(&r.owner));
    assert(br_owner_init(&r.owner,ops,&r,true));
    assert(!pthread_create(&r.worker,NULL,game,&r));
    while (!atomic_load(&r.writing)) sched_yield();
    input(&menu,&r.owner,'+');
    assert(menu.choice==BR_GAME);
    input(&menu,&r.owner,'*');
    input(&menu,&r.owner,'*');
    assert(menu.choice==BR_RESUME_ROW);
    input(&menu,&r.owner,'D');
    input(&menu,&r.owner,'A');
    assert(menu.choice==BR_CONFIRM && atomic_load(&r.owner.phase)==BR_PLAYING);
    input(&menu,&r.owner,'B');
    assert(menu.choice==BR_LIBRARY_ROW && atomic_load(&r.owner.phase)==BR_PLAYING);
    if (race) {
        pthread_t threads[6];
        for (int i=0;i<6;i++) assert(!pthread_create(threads+i,NULL,request,&r));
        for (int i=0;i<6;i++) assert(!pthread_join(threads[i],NULL));
        assert(atomic_load(&r.requests)==1);
    } else {
        input(&menu,&r.owner,'A');
        input(&menu,&r.owner,'A');
        assert(menu.choice==BR_GAME);
    }
    assert(!br_request_return(&r.owner));
    assert(br_owner_step(&r.owner,false)==BR_SAVING);
    for (int step=BR_SAVING;step<=BR_HANDOFF;++step) {
        if (failure==(unsigned)step) {
            assert((int)br_owner_step(&r.owner,false)==step && r.owner.failed);
            r.fail_on=0;
            for (int i=0;i<10;i++) assert((int)br_owner_step(&r.owner,false)==step);
        }
        if (step==BR_SAVING || step==BR_DRAINING) {
            for (int i=0;i<1000;i++) assert((int)br_owner_step(&r.owner,true)==step);
            assert(!r.scheduled && !r.released && r.memory);
            if (step==BR_SAVING) {
                assert(!atomic_load(&r.stop));
                atomic_store(&r.allow_write,true);
                while (!atomic_load(&r.written)) sched_yield();
            } else r.fence=true;
        }
        assert((int)br_owner_step(&r.owner,true)==step+1);
        assert(!br_request_return(&r.owner));
    }
    assert(br_owner_step(&r.owner,true)==BR_RETURNED && r.scheduled==1);
    rewind(r.save);
    unsigned value=0;
    assert(fread(&value,sizeof value,1,r.save)==1 && value==42);
    assert(fgetc(r.save)==EOF && !ferror(r.save) && !fclose(r.save));
}
int main(void) {
    const pid_t host=getpid();
    for (int pass=0;pass<20;pass++) {
        test(0,pass%2);
        for (int step=BR_SAVING;step<=BR_HANDOFF;step++) test(step,pass%2);
    }
    assert(getpid()==host);
    puts("PASS 120 live sessions: real writes, joins, delayed fence, retry at every stage, concurrent input, same host");
}
