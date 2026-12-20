// SPDX-License-Identifier: GPL-2.0-only
#include "switch1/direct_media.h"
#include "diagnostic_log.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint32_t nx2_shown;
static int endpoint, payload, mode, calls;
static pthread_barrier_t entered, unblock;
static int append(void *out, void *b) {
    assert(out == &endpoint && b == &payload);
    ++calls;
    if (mode == 3) {
        pthread_barrier_wait(&entered);
        pthread_barrier_wait(&unblock);
    }
    return mode == 2 ? 0 : 1;
}
static uint32_t start(void *out) { assert(out == &endpoint); return mode == 4 ? 0xa302 : 0; }
static void *release(void *out) { assert(out == &endpoint); return mode == 1 ? &payload : NULL; }
static int (*submit)(void *,void *);
static void *send_buffer(void *unused) {
    (void)unused;
    assert(submit(&endpoint, &payload) == 1);
    return NULL;
}
static char report[1024];
static const char *note(char *p) {
    IzDiagnosticLog log = {.text=p,.cropped=true};
    return iz_direct_media_note(&log);
}

int main(int argc, char **argv) {
    assert(argc == 2);
    mode = atoi(argv[1]);
    const char *a="_ZN2nn5audio20AppendAudioOutBufferEPNS0_8AudioOutEPNS0_14AudioOutBufferE";
    const char *s="_ZN2nn5audio13StartAudioOutEPNS0_8AudioOutE";
    const char *r="_ZN2nn5audio25GetReleasedAudioOutBufferEPNS0_8AudioOutE";
    assert(!br_media_sample(report,sizeof report,0,20,0));
    br_media_source(mode==1, 2, 1);
    assert(!br_media_sample(report,sizeof report,0,0,0));
    assert(!br_media_audio(a,NULL,0));
    assert(br_media_audio("other",append,0) == (void *)append);
    assert(br_media_audio("_ZN2nn5audio20AppendAudioOutBuffer",append,0) == (void *)append);
    submit=br_media_audio(a,append,0);
    assert(submit != append && submit == br_media_audio(a,append,0));
    assert(br_media_audio(a,start,0) == (void *)start);
    uint32_t (*begin)(void*)=br_media_audio(s,start,0);
    void *(*poll)(void*)=br_media_audio(r,release,0);
    br_media_read_begin();
    br_media_read_end(1024,1024,0,11);
    br_media_read_begin();
    assert(br_media_sample(report,sizeof report,10,0,0));
    assert(strstr(report,"reads=2 done=1") && strstr(report,mode==1?"source=folder":"source=archive"));
    br_media_read_end(1024,mode==7?31:1024,mode==8?0x202:0,334);
    if (mode!=9)
        br_media_first_call("_ZN5movie12VideoDecoder19GetOutputReadyEventEPPN2nn2os15SystemEventTypeE");
    br_media_first_call("_ZN5movie12AudioDecoder19GetOutputReadyEventEPPN2nn2os15SystemEventTypeE");
    nx2_shown=25;
    pthread_t thread;
    if (mode == 3) {
        assert(!pthread_barrier_init(&entered,NULL,2));
        assert(!pthread_barrier_init(&unblock,NULL,2));
        assert(!pthread_create(&thread,NULL,send_buffer,NULL));
        pthread_barrier_wait(&entered);
    } else assert(submit(&endpoint,&payload)==(mode!=2));
    assert(calls==1);
    assert(!br_media_sample(report,12,2010,25,0));
    assert(br_media_sample(report,sizeof report,2010,25,0));
    assert(strstr(report,"slow250=1 max_ms=334"));
    if (mode!=7 && mode!=8) assert(!note(report));
    if (mode==1 || mode==4) {
        nx2_shown=26;
        assert(begin(&endpoint)==(mode==4?0xa302u:0u));
        assert(poll(&endpoint)==(mode==1?&payload:NULL));
    }
    if (mode==5) {
        br_media_movie(BR_PLACEHOLDER_CONFIG);
        br_media_movie(BR_PLACEHOLDER_START);
        br_media_movie(BR_PLACEHOLDER_INPUT);
        br_media_movie(BR_PLACEHOLDER_FRAME);
        br_media_movie(BR_PLACEHOLDER_COPY);
    }
    nx2_shown=mode==6?25:144;
    assert(!!br_media_audio_waiting()==(mode==0 || mode==6));
    assert(br_media_sample(report,sizeof report,4010,nx2_shown,0));
    puts(report);
    const char *hint=note(report);
    switch (mode) {
    case 0:
        assert(hint && strstr(hint,"accepted") && strstr(report,"append=25 return=25 start=-1"));
        assert(begin(&endpoint)==0);
        assert(!br_media_audio_waiting());
        assert(br_media_sample(report,sizeof report,6010,200,0) && !note(report));
        break;
    case 1: assert(!hint && strstr(report,"state=released") && strstr(report,"start=26 released=26")); break;
    case 2: assert(hint && strstr(hint,"rejected")); break;
    case 3:
        assert(hint && strstr(hint,"No return") && strstr(report,"return=-1"));
        pthread_barrier_wait(&unblock);
        assert(!pthread_join(thread,NULL));
        pthread_barrier_destroy(&entered);
        pthread_barrier_destroy(&unblock);
        assert(br_media_sample(report,sizeof report,6010,200,0));
        assert(strstr(report,"return=144") && strstr(report,"state=no-start"));
        break;
    case 4: assert(hint && strstr(hint,"error on start") && strstr(report,"first_rc=a302")); break;
    case 5: assert(hint && strstr(hint,"dark frame") && strstr(report,"copies=1")); break;
    case 6: case 9: assert(!hint); break;
    case 7: case 8: assert(hint && strstr(hint,"RomFS read")); break;
    default: abort();
    }
    assert(!note("[media] state=no-start\n[media] state=released\n"));
    assert(!note("[media] state=read-error-more\n"));
    assert(!note("[media] state=read-error"));
    assert(!note("other [media] state=read-error\n"));
    unsigned written=0;
    for (unsigned i=1;i<=2000;i++)
        written+=!!br_media_sample(report,sizeof report,6010+i*2000,200+i*50,0);
    assert(written<24);
    assert(br_media_sample(report,sizeof report,4100000,200000,1));
    assert(!br_media_sample(report,sizeof report,4110000,200000,1));
}
