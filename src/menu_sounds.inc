// SPDX-License-Identifier: GPL-2.0-only
// One buffer belongs to audout until it is returned. Never wait for a cue,
// queue late sounds or change the device volume.
#include <math.h>

typedef enum { BR_TICK, BR_PICK, BR_BACK } BrMenuCue;
static struct {
    bool open, playing, pending, failed;
    uint64_t submitted;
    AudioOutBuffer buffer;
} menu_audio;
static int16_t menu_pcm[4096] __attribute__((aligned(4096)));

static void br_sound_close(bool failed) {
    if (menu_audio.playing) audoutStopAudioOut();
    if (menu_audio.open) audoutExit();
    memset(&menu_audio,0,sizeof menu_audio);
    menu_audio.failed=failed;
}

// Short sine tones with a rounded attack and decay. Generate only on input.
static size_t br_sound_samples(BrMenuCue cue,unsigned level) {
    static const unsigned hz[]={740,988,554};
    static const unsigned peak[]={0,1300,2600,4600};
    unsigned frames=cue==BR_TICK ? 960 : 1920;
    double phase=6.283185307179586*hz[cue]/48000.0;
    double scale=2.0*cos(phase), a=0, b=sin(phase);
    for (unsigned i=0;i<frames;i++) {
        const double t=(double)i/(frames-1);
        const double env=6.75*t*(1-t)*(1-t);
        const int16_t value=(int16_t)(a*env*peak[level]);
        menu_pcm[2*i]=menu_pcm[2*i+1]=value;
        const double next=scale*b-a;
        a=b;
        b=next;
    }
    return frames*2*sizeof(int16_t);
}

static void br_sound_play(BrMenuCue cue,unsigned level,uint64_t now) {
    if (!level || level>=BR_SOUND_LEVELS) { br_sound_close(false); return; }
    if (menu_audio.failed || (unsigned)cue>BR_BACK) return;
    if (menu_audio.pending) {
        const uint64_t elapsed=now-menu_audio.submitted;
        if (elapsed<UINT64_C(45000000)) return;
        AudioOutBuffer *released=NULL;
        uint32_t count=0;
        if (R_FAILED(audoutGetReleasedAudioOutBuffer(&released,&count))) goto fail;
        if (!count) {
            if (elapsed>UINT64_C(1000000000)) goto fail;
            return;
        }
        if (count!=1 || released!=&menu_audio.buffer) goto fail;
        menu_audio.pending=false;
    }
    if (!menu_audio.open) {
        if (R_FAILED(audoutInitialize())) goto fail;
        menu_audio.open=true;
        if (R_FAILED(audoutStartAudioOut())) goto fail;
        menu_audio.playing=true;
    }
    menu_audio.buffer=(AudioOutBuffer){.buffer=menu_pcm,.buffer_size=sizeof menu_pcm,
        .data_size=br_sound_samples(cue,level)};
    if (R_FAILED(audoutAppendAudioOutBuffer(&menu_audio.buffer))) goto fail;
    menu_audio.pending=true;
    menu_audio.submitted=now;
    return;
fail:
    br_sound_close(true);
}
