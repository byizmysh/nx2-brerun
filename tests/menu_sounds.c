// SPDX-License-Identifier: GPL-2.0-only
// Test with a synchronous fake audio service. Waiting for playback is never needed.
#include "library_preferences.h"
#include <assert.h>
#include <stdlib.h>

typedef struct {
    void *buffer;
    uint64_t buffer_size, data_size;
} AudioOutBuffer;
static AudioOutBuffer *owned;
static unsigned init,starts,appends,queries,stops,exits;
enum { NORMAL,NO_SERVICE,START_FAIL,APPEND_FAIL,STILL_PLAYING,RELEASE_FAIL,BAD_BUFFER };
static unsigned fault;
#define R_FAILED(x) ((x)!=0)
static int audoutInitialize(void) { ++init; return fault==NO_SERVICE; }
static int audoutStartAudioOut(void) { ++starts; return fault==START_FAIL; }
static int audoutAppendAudioOutBuffer(AudioOutBuffer *buffer) {
    ++appends;
    assert(!owned && buffer->buffer && !((uintptr_t)buffer->buffer%4096));
    assert(buffer->buffer_size==8192 && buffer->data_size<=buffer->buffer_size);
    assert(buffer->data_size==3840 || buffer->data_size==7680);
    if (fault==APPEND_FAIL) return 1;
    owned=buffer;
    return 0;
}
static int audoutGetReleasedAudioOutBuffer(AudioOutBuffer **buf,uint32_t *n) {
    ++queries;
    assert(owned);
    if (fault==RELEASE_FAIL) return 1;
    if (fault==STILL_PLAYING) { *n=0; return 0; }
    *buf=fault==BAD_BUFFER ? NULL : owned;
    owned=NULL;
    *n=1;
    return 0;
}
static int audoutStopAudioOut(void) { ++stops;return 0; }
static void audoutExit(void) { ++exits;owned=NULL; }
#include "menu_sounds.inc"

int main(void) {
    br_sound_play(BR_TICK,0,0);
    br_sound_play(BR_TICK,BR_SOUND_LEVELS,0);
    assert(!init && !appends && !queries);
    for (unsigned kind=0;kind<=BR_BACK;kind++) {
        int prior=0;
        for (unsigned level=1;level<BR_SOUND_LEVELS;level++) {
            size_t samples=br_sound_samples((BrMenuCue)kind,level)/sizeof(int16_t);
            assert(!menu_pcm[0] && !menu_pcm[samples-1]);
            int peak=0;
            for (size_t i=0;i<samples;i+=2) {
                assert(menu_pcm[i]==menu_pcm[i+1]);
                if (abs(menu_pcm[i])>peak) peak=abs(menu_pcm[i]);
            }
            assert(peak>prior && peak<=4600);
            prior=peak;
        }
    }
    br_sound_play(BR_TICK,1,1);
    assert(owned && init==1 && starts==1 && appends==1);
    int16_t original[4096];
    memcpy(original,menu_pcm,sizeof original);
    for (unsigned i=1;i<1000;i++) br_sound_play(BR_PICK,3,i*40000u);
    assert(appends==1 && !queries);
    fault=STILL_PLAYING;
    br_sound_play(BR_PICK,3,75000000);
    assert(appends==1 && queries==1 && !memcmp(original,menu_pcm,sizeof original));
    fault=NORMAL;
    br_sound_play(BR_PICK,3,150000000);
    assert(appends==2 && queries==2 && memcmp(original,menu_pcm,sizeof original));
    br_sound_play(BR_BACK,0,150000001);
    assert(!owned && !menu_audio.open && !menu_audio.failed && exits==1 && stops==1);
    for (fault=NO_SERVICE;fault<=BAD_BUFFER;fault++) {
        unsigned before=init;
        br_sound_play(BR_TICK,1,0);
        br_sound_play(BR_PICK,2,2000000000);
        for (int i=0;i<20;i++) br_sound_play(BR_BACK,3,2100000000);
        assert(init==before+1 && !owned && !menu_audio.open && menu_audio.failed);
        br_sound_close(false);
    }
    fault=NORMAL;
    br_sound_play(BR_BACK,2,1);
    assert(owned);
    br_sound_close(false);
    br_sound_close(false);
    assert(!owned && init==exits+1 && starts==stops+1);
    puts("PASS menu tones, level, mute, service failure, busy output, bounded retries and cleanup");
}
