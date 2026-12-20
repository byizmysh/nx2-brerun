// SPDX-License-Identifier: GPL-2.0-only
#include "switch1/direct_media.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

uint32_t nx2_shown;
static int objects[16], holders[8], group, unrelated;
static void *winner;
static int queries, signals, waits, gated, settings;
static uintptr_t set_string(void *data, const char *key, const char *value) {
    assert(data == &objects[0] && key && value);
    ++settings;
    return 0x1234;
}
static pthread_barrier_t pause_in, pause_out;
static void gate(void) {
    pthread_barrier_wait(&pause_in);
    pthread_barrier_wait(&pause_out);
}
static uint32_t get(void *decoder, void **event) {
    ++queries;
    if (gated==1) gate();
    if (!decoder) return 0x210;
    if (event) *event = decoder;
    return 0;
}
static uint32_t alternate(void *ignored,void **out) { (void)ignored; (void)out; return 17; }
static void pair(void *a,void *b) { assert(a && b); }
static void single(void *a) { assert(a); }
static void signal_one(void *a) { assert(a); ++signals; }
static void *wait_one(void *a) {
    ++waits;
    assert(a);
    if (gated==2) gate();
    return winner;
}
static void *(*wait_for)(void *);
static uint32_t (*query[6])(void *,void **);
static void *thread_main(void *unused) {
    (void)unused;
    if (gated==1) {
        void *out=NULL;
        assert(query[0](&objects[0],&out)==0 && out==&objects[0]);
    } else assert(wait_for(&group)==winner);
    return NULL;
}
static char report[2048];
static void check(const char *channel, const char *part) {
    char *start=strstr(report,channel);
    assert(start);
    char *end=strchr(start,'\n');
    char *value=strstr(start,part);
    assert(end && value && value < end);
}
static void sample(void) {
    size_t n=br_player_sample(report,sizeof report,++nx2_shown,0);
    assert(n && n==strlen(report));
    assert(!strstr(report,"0x"));
}
#define EVENT(type,op) "_ZN5movie12" type "Decoder" op "EPPN2nn2os15SystemEventTypeE"
int main(int argc,char **argv) {
    (void)argv;
    const char *names[]={
        EVENT("Video","19GetOutputReadyEvent"), EVENT("Video","18GetInputReadyEvent"),
        EVENT("Video","21GetFormatChangedEvent"), EVENT("Audio","19GetOutputReadyEvent"),
        EVENT("Audio","18GetInputReadyEvent"), EVENT("Audio","21GetFormatChangedEvent")};
    const char *channels[]={"video-out ","video-in ","video-format ","audio-out ","audio-in ","audio-format "};
    for (unsigned i=0;i<6;++i) {
        assert(!br_player_binding(names[i],NULL));
        query[i]=br_player_binding(names[i],get);
        assert(query[i]!=get && query[i]==br_player_binding(names[i],get));
    }
    assert(br_player_binding("other",get)==(void*)get);
    assert(br_player_binding("_ZN2nn2os12TimedWaitAnyEPNS0_13MultiWaitTypeENS_8TimeSpanE",get)==(void*)get);
    void (*init)(void *,void *)=br_player_binding("_ZN2nn2os25InitializeMultiWaitHolderEPNS0_19MultiWaitHolderTypeEPNS0_15SystemEventTypeE",pair);
    void (*link_one)(void *,void *)=br_player_binding("_ZN2nn2os19LinkMultiWaitHolderEPNS0_13MultiWaitTypeEPNS0_19MultiWaitHolderTypeE",pair);
    void (*unlink_one)(void *)=br_player_binding("_ZN2nn2os21UnlinkMultiWaitHolderEPNS0_19MultiWaitHolderTypeE",single);
    void (*finish)(void *)=br_player_binding("_ZN2nn2os23FinalizeMultiWaitHolderEPNS0_19MultiWaitHolderTypeE",single);
    void (*notify)(void *)=br_player_binding("_ZN2nn2os17SignalSystemEventEPNS0_15SystemEventTypeE",signal_one);
    wait_for=br_player_binding("_ZN2nn2os7WaitAnyEPNS0_13MultiWaitTypeE",wait_one);
    assert(!br_player_sample(report,sizeof report,0,0));
    assert(!wait_for(&unrelated) && waits==1);
    uintptr_t (*mime)(void *,const char *,const char *) =
        br_player_binding("_ZN5movie9MediaData9SetStringEPKcS2_",set_string);
    assert(mime(objects,"title","audio/opus")==0x1234);
    if (argc>1) {
        mime(objects,"mime","video/x-vnd.on2.vp9");
        mime(objects,"mime","video/raw");
        for (unsigned i=0;i<=2;i+=2) {
            void *out=NULL;
            assert(!query[i](&objects[i],&out) && out==&objects[i]);
            init(&holders[i],out);
            link_one(&group,&holders[i]);
        }
        assert(!br_player_output_stalled());
        winner=&holders[0]; assert(wait_for(&group)==winner);
        assert(br_player_output_stalled());
        winner=&holders[2]; assert(wait_for(&group)==winner);
        assert(!br_player_output_stalled());
        return 0;
    }
    assert(mime(objects,"mime","video/avc")==0x1234);
    assert(mime(objects,"mime","audio/mp4a-latm")==0x1234);
    assert(settings==3);
    pthread_t thread;
    assert(!pthread_barrier_init(&pause_in,NULL,2));
    assert(!pthread_barrier_init(&pause_out,NULL,2));
    gated=1;
    assert(!pthread_create(&thread,NULL,thread_main,NULL));
    pthread_barrier_wait(&pause_in);
    assert(!br_player_sample(report,10,1,0));
    sample();
    check("video-out ","queries=1 returned=0");
    check("[player] media_types=", "media_types=2 video=H264 audio=AAC");
    assert(!strstr(report,"opus"));
    pthread_barrier_wait(&pause_out);
    assert(!pthread_join(thread,NULL));
    gated=0;
    for (unsigned i=0;i<6;++i) {
        void *out=NULL;
        if(i) assert(!query[i](&objects[i],&out) && out==&objects[i]);
        init(&holders[i],&objects[i]);
        link_one(&group,&holders[i]);
    }
    assert(queries==6);
    // A real wait can be blocked while the writer runs. No extra waits or
    // notifications are allowed, and a different event may release it.
    gated=2;
    winner=&holders[3];
    assert(!pthread_create(&thread,NULL,thread_main,NULL));
    pthread_barrier_wait(&pause_in);
    notify(&objects[0]);
    sample();
    check("presents=", "bound=1fff conflicts=0 skipped=0 waits=1 returned=0");
    check("video-out ","signals=1 wakes=0");
    assert(signals==1 && waits==2);
    pthread_barrier_wait(&pause_out);
    assert(!pthread_join(thread,NULL));
    gated=0;
    sample();
    check("audio-out ","wakes=1");
    check("video-out ","wakes=0");
    for (unsigned i=0;i<6;++i) {
        winner=&holders[i];
        assert(wait_for(&group)==winner);
    }
    sample();
    for (unsigned i=0;i<6;++i) check(channels[i],i==3?"wakes=2":"wakes=1");
    puts(report);

    // Reusing the same address during a blocked wait cannot attribute a wake
    // to the replacement event. A failed query must not use a stale output.
    gated=2;
    winner=&holders[0];
    assert(!pthread_create(&thread,NULL,thread_main,NULL));
    pthread_barrier_wait(&pause_in);
    unlink_one(&holders[0]);
    finish(&holders[0]);
    init(&holders[0],&objects[0]);
    link_one(&group,&holders[0]);
    pthread_barrier_wait(&pause_out);
    assert(!pthread_join(thread,NULL));
    gated=0;
    void *stale=&objects[0];
    assert(query[0](NULL,&stale)==0x210 && stale==&objects[0]);
    notify(stale);
    assert(wait_for(&group)==winner);
    sample();
    check("video-out ","rc=210 events=1 changes=1");
    check("video-out ","signals=1 wakes=1");
    check("presents=","other=2");
    assert(query[1](&objects[3],&stale)==0);
    init(&holders[6],&objects[3]);
    link_one(&group,&holders[6]);
    winner=&holders[6];
    assert(wait_for(&group)==winner);
    assert(br_player_binding(names[0],alternate)==(void*)alternate);
    sample();
    check("presents=","ambiguous=1");
    check("presents=","conflicts=1");
    check("audio-out ","wakes=2");
    check("video-in ","wakes=1");
    pthread_barrier_destroy(&pause_in);
    pthread_barrier_destroy(&pause_out);
    assert(mime(objects,"mime","video/private-string")==0x1234);
    unsigned more=0;
    for(unsigned i=0;i<1000;++i) more+=!!br_player_sample(report,sizeof report,i,0);
    assert(more==2);
    assert(br_player_sample(report,sizeof report,1100,1));
    assert(strstr(report,"video=multiple") && !strstr(report,"private-string"));
    assert(!br_player_sample(report,sizeof report,1101,1));
    puts("PASS six channels, pending query and wait, actual winner, stale output, reused holder, ambiguity and bounded reports");
}
