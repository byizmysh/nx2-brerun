// SPDX-License-Identifier: GPL-2.0-only
#include "direct_media.h"

#include <stdio.h>
#include <string.h>

// The app already obtains the decoder events and waits on them. Observing
// its calls avoids consuming an auto-clear event or changing the wait set.
// Event identities are compared only, never followed or written to the log.
enum Channel { VIDEO_OUT, VIDEO_IN, VIDEO_FORMAT, AUDIO_OUT, AUDIO_IN, AUDIO_FORMAT, CHANNELS };
static const char *const labels[] = {"video-out", "video-in", "video-format", "audio-out", "audio-in", "audio-format"};
extern uint32_t nx2_shown;

typedef struct {
    void *event, *holder, *group;
    unsigned queries, returns, status, registrations, links, waits, wakes, signals, first_wake;
    unsigned changes, generation;
} ChannelInfo;

static struct {
    ChannelInfo ch[CHANNELS];
    unsigned wait_calls, wait_returns, other, ambiguous;
} player;
static unsigned active, busy, skipped, coverage, conflicts;

// Never wait for a game thread. Diagnostics are expendable, and contention
// invalidates negative conclusions. No lock spans a call into the SDK.
static int enter(void) {
    if (!__atomic_exchange_n(&busy, 1, __ATOMIC_ACQUIRE)) return 1;
    __atomic_add_fetch(&skipped, 1, __ATOMIC_RELAXED);
    return 0;
}
static void leave(void) { __atomic_store_n(&busy, 0, __ATOMIC_RELEASE); }
static int tracking(void) { return __atomic_load_n(&active, __ATOMIC_RELAXED); }

// Keep only known codec labels from media type declarations. No application
// strings or packet data are retained. A declared type is not proof of decode.
static uintptr_t (*set_string)(void *, const char *, const char *);
static unsigned video_types, audio_types, declarations;
enum { VP9_INDEX = 2, RAW_INDEX = 11 };
static const struct { const char *mime, *label; int video; } types[] = {
    {"video/avc", "H264", 1}, {"video/hevc", "HEVC", 1},
    [VP9_INDEX] = {"video/x-vnd.on2.vp9", "VP9", 1}, {"video/x-vnd.on2.vp8", "VP8", 1},
    {"video/av01", "AV1", 1}, {"video/mp4v-es", "MPEG4", 1},
    {"audio/mp4a-latm", "AAC", 0}, {"audio/opus", "Opus", 0},
    {"audio/vorbis", "Vorbis", 0}, {"audio/mpeg", "MP3", 0},
    {"audio/raw", "PCM", 0}, [RAW_INDEX] = {"video/raw", "raw", 1}
};
static const char *codec_name(unsigned bits) {
    if (!bits) return "unseen";
    if (bits & (bits-1)) return "multiple";
    for (unsigned i=0; i<sizeof types/sizeof *types; ++i)
        if (bits == (1u<<i)) return types[i].label;
    return "other";
}
// Only an unambiguous VP9 input is eligible. A raw output declaration is
// independent of the input format. Unknown and mixed inputs stay native.
int br_player_vp9(void) {
    unsigned bits=__atomic_load_n(&video_types, __ATOMIC_RELAXED);
    return (bits & ~(1u<<RAW_INDEX)) == (1u<<VP9_INDEX);
}

int br_player_output_stalled(void) {
    if (!br_player_vp9() || __atomic_load_n(&conflicts,__ATOMIC_RELAXED) || !enter()) return 0;
    const ChannelInfo *out=&player.ch[VIDEO_OUT], *fmt=&player.ch[VIDEO_FORMAT];
    const int stalled=!player.ambiguous && out->links && fmt->links &&
        !out->changes && !fmt->changes && out->wakes==1 && !fmt->wakes && !fmt->signals;
    leave();
    return stalled;
}

static void video_labels(unsigned bits, char *out, size_t room) {
    size_t at=0;
    out[0]=0;
    for (unsigned i=0; bits && i<31; ++i) {
        const unsigned bit=1u<<i;
        if (!(bits & bit)) continue;
        int n=snprintf(out+at, room-at, "%s%s", at ? "," : "", codec_name(bit));
        if (n<0 || (size_t)n>=room-at) break;
        at+=(size_t)n;
        bits &= ~bit;
    }
}

static uintptr_t observe_string(void *data, const char *key, const char *value) {
    if (key && value && !strcmp(key, "mime")) {
        unsigned bit = 1u<<30;
        const int video = !strncmp(value, "video/", 6);
        if (video || !strncmp(value, "audio/", 6)) {
            if (!strcmp(value, "video/vp9")) bit = 1u<<VP9_INDEX;
            if (!strcmp(value, "video/x-raw")) bit = 1u<<RAW_INDEX;
            for (unsigned i=0; i<sizeof types/sizeof *types; ++i)
                if (types[i].video == video && !strcmp(types[i].mime, value)) { bit = 1u<<i; break; }
            __atomic_fetch_or(video ? &video_types : &audio_types, bit, __ATOMIC_RELAXED);
            __atomic_add_fetch(&declarations, 1, __ATOMIC_RELAXED);
        }
    }
    return set_string(data, key, value);
}

typedef uint32_t (*Query)(void *, void **);
static Query get_event[CHANNELS];
static void (*init_holder)(void *, void *), (*link_holder)(void *, void *);
static void (*unlink_holder)(void *), (*finalize_holder)(void *), (*signal_event)(void *);
static void *(*wait_any)(void *);

static uint32_t query(enum Channel k, void *decoder, void **out) {
    __atomic_store_n(&active, 1, __ATOMIC_RELAXED);
    if (enter()) {
        player.ch[k].queries++;
        leave();
    }
    const uint32_t rc = get_event[k](decoder, out);
    if (enter()) {
        ChannelInfo *c = &player.ch[k];
        c->returns++;
        c->status = rc;
        // A failed call may leave an old pointer in the caller's output.
        void *event = !rc && out ? *out : NULL;
        if (event != c->event) {
            if (c->event) c->changes++;
            ++c->generation;
            c->event = event;
            c->holder = c->group = NULL;
        }
        if (event) c->registrations++;
        leave();
    }
    return rc;
}
#define GETTER(name, kind) static uint32_t name(void *d, void **out) { return query(kind, d, out); }
GETTER(video_out, VIDEO_OUT)
GETTER(video_in, VIDEO_IN)
GETTER(video_format, VIDEO_FORMAT)
GETTER(audio_out, AUDIO_OUT)
GETTER(audio_in, AUDIO_IN)
GETTER(audio_format, AUDIO_FORMAT)
#undef GETTER

static void observe_init(void *holder, void *event) {
    init_holder(holder, event);
    if (!tracking() || !holder || !enter()) return;
    for (unsigned i = 0; i < CHANNELS; ++i) {
        ChannelInfo *c = &player.ch[i];
        if (c->holder == holder) {
            ++c->generation;
            c->group = c->holder = NULL;
        }
        if (event && c->event == event) {
            if (c->holder) c->changes++;
            ++c->generation;
            c->holder = holder;
            c->group = NULL;
        }
    }
    leave();
}

static void observe_link(void *group, void *holder) {
    link_holder(group, holder);
    if (!tracking() || !group || !holder || !enter()) return;
    for (unsigned i = 0; i < CHANNELS; ++i) {
        ChannelInfo *c = &player.ch[i];
        if (c->holder == holder) {
            ++c->generation;
            c->group = group;
            c->links++;
        }
    }
    leave();
}

static void forget(void *holder, int final) {
    if (!tracking() || !holder || !enter()) return;
    for (unsigned i = 0; i < CHANNELS; ++i) {
        ChannelInfo *c = &player.ch[i];
        if (c->holder == holder) {
            ++c->generation;
            c->group = NULL;
            if (final) c->holder = NULL;
        }
    }
    leave();
}
static void observe_unlink(void *holder) { forget(holder, 0); unlink_holder(holder); }
static void observe_finalize(void *holder) { forget(holder, 1); finalize_holder(holder); }

static void observe_signal(void *event) {
    signal_event(event);
    if (!tracking() || !event || !enter()) return;
    for (unsigned i = 0; i < CHANNELS; ++i)
        if (player.ch[i].event == event) player.ch[i].signals++;
    leave();
}

static void *observe_wait(void *group) {
    if (!tracking() || !group || !enter()) return wait_any(group);
    unsigned mask = 0, generation[CHANNELS] = {0};
    for (unsigned i = 0; i < CHANNELS; ++i) {
        if (player.ch[i].group != group) continue;
        mask |= 1u << i;
        generation[i] = player.ch[i].generation;
        player.ch[i].waits++;
    }
    if (mask) player.wait_calls++;
    leave();
    void *winner = wait_any(group);
    if (mask && enter()) {
        player.wait_returns++;
        unsigned found = 0, matching = 0;
        for (unsigned i = 0; i < CHANNELS; ++i) {
            ChannelInfo *c = &player.ch[i];
            if (winner && (mask & (1u << i)) && c->generation == generation[i] &&
                c->group == group && c->holder == winner) {
                found = i;
                ++matching;
            }
        }
        if (matching == 1) {
            ChannelInfo *c = &player.ch[found];
            if (!c->wakes++) c->first_wake = __atomic_load_n(&nx2_shown, __ATOMIC_RELAXED);
        } else if (matching) player.ambiguous++;
        else player.other++;
        leave();
    }
    return winner;
}

// Only recognized bindings in the existing Switch 1 Direct call table.
// Preserve the selected destination, including the performance overlay.
void *br_player_binding(const char *name, void *target) {
    if (!target || !name || *name != '_' || (!strstr(name, "ReadyEvent") && !strstr(name, "FormatChangedEvent") &&
        !strstr(name, "MultiWait") && !strstr(name, "SignalSystemEvent") && !strstr(name, "MediaData9SetString"))) return target;
#define MOVIE(kind, suffix) "_ZN5movie12" kind "Decoder" suffix "EPPN2nn2os15SystemEventTypeE"
#define BIND(key, slot, fn, bit) if (!strcmp(name, key)) { \
    if (slot && (void *)slot != target) { __atomic_fetch_or(&conflicts, 1u << (bit), __ATOMIC_RELAXED); return target; } \
    if (!slot) slot = (__typeof__(slot))target; \
    __atomic_fetch_or(&coverage, 1u << (bit), __ATOMIC_RELAXED); \
    return (void *)fn; \
}
    BIND(MOVIE("Video", "19GetOutputReadyEvent"), get_event[VIDEO_OUT], video_out, VIDEO_OUT)
    BIND(MOVIE("Video", "18GetInputReadyEvent"), get_event[VIDEO_IN], video_in, VIDEO_IN)
    BIND(MOVIE("Video", "21GetFormatChangedEvent"), get_event[VIDEO_FORMAT], video_format, VIDEO_FORMAT)
    BIND(MOVIE("Audio", "19GetOutputReadyEvent"), get_event[AUDIO_OUT], audio_out, AUDIO_OUT)
    BIND(MOVIE("Audio", "18GetInputReadyEvent"), get_event[AUDIO_IN], audio_in, AUDIO_IN)
    BIND(MOVIE("Audio", "21GetFormatChangedEvent"), get_event[AUDIO_FORMAT], audio_format, AUDIO_FORMAT)
    BIND("_ZN2nn2os25InitializeMultiWaitHolderEPNS0_19MultiWaitHolderTypeEPNS0_15SystemEventTypeE", init_holder, observe_init, 6)
    BIND("_ZN2nn2os19LinkMultiWaitHolderEPNS0_13MultiWaitTypeEPNS0_19MultiWaitHolderTypeE", link_holder, observe_link, 7)
    BIND("_ZN2nn2os21UnlinkMultiWaitHolderEPNS0_19MultiWaitHolderTypeE", unlink_holder, observe_unlink, 8)
    BIND("_ZN2nn2os23FinalizeMultiWaitHolderEPNS0_19MultiWaitHolderTypeE", finalize_holder, observe_finalize, 9)
    BIND("_ZN2nn2os7WaitAnyEPNS0_13MultiWaitTypeE", wait_any, observe_wait, 10)
    BIND("_ZN2nn2os17SignalSystemEventEPNS0_15SystemEventTypeE", signal_event, observe_signal, 11)
    BIND("_ZN5movie9MediaData9SetStringEPKcS2_", set_string, observe_string, 12)
#undef BIND
#undef MOVIE
    return target;
}

// Existing log writer only. Counters accumulate across decoder instances.
// The most recently registered event for each role is tracked. Replacements
// and incomplete observations are reported to avoid treating silence as proof.
size_t br_player_sample(char *text, size_t room, uint32_t frames, int closing) {
    static unsigned samples, final, previous;
    const unsigned declared = __atomic_load_n(&declarations, __ATOMIC_RELAXED);
    if (!text || !room || (!tracking() && !declared) || final || (!closing && samples >= 16) || !enter()) return 0;
    const __typeof__(player) snap = player;
    leave();
    const unsigned video = __atomic_load_n(&video_types, __ATOMIC_RELAXED);
    const unsigned audio = __atomic_load_n(&audio_types, __ATOMIC_RELAXED);
    static unsigned old_video, old_audio;
    unsigned stages = (unsigned)(snap.wait_calls != snap.wait_returns) << 30;
    for (unsigned i = 0; i < CHANNELS; ++i) {
        const ChannelInfo *c = &snap.ch[i];
        stages |= ((unsigned)!!c->returns | (!!c->links << 1) | (!!c->waits << 2) |
                  (!!c->wakes << 3) | (!!c->signals << 4)) << (i * 5);
    }
    if (!closing && samples >= 8 && previous == stages && old_video == video && old_audio == audio) return 0;
    char codecs[80];
    video_labels(video,codecs,sizeof codecs);
    int n = snprintf(text, room,
        "[player] presents=%u bound=%x conflicts=%x skipped=%u waits=%u returned=%u other=%u ambiguous=%u\n"
        "[player] media_types=%u video=%s audio=%s video_set=%s\n",
        frames, __atomic_load_n(&coverage, __ATOMIC_RELAXED), __atomic_load_n(&conflicts, __ATOMIC_RELAXED),
        __atomic_load_n(&skipped, __ATOMIC_RELAXED), snap.wait_calls, snap.wait_returns, snap.other, snap.ambiguous,
        declared, codec_name(video), codec_name(audio), video ? codecs : "unseen");
    if (n <= 0 || (size_t)n >= room) return 0;
    size_t used = (size_t)n;
    for (unsigned i = 0; i < CHANNELS; ++i) {
        const ChannelInfo *c = &snap.ch[i];
        if (!c->queries && !c->returns) continue;
        n = snprintf(text+used, room-used,
            "[player] %s queries=%u returned=%u rc=%x events=%u changes=%u links=%u waits=%u signals=%u wakes=%u first=%lld\n",
            labels[i], c->queries, c->returns, c->status, c->registrations, c->changes,
            c->links, c->waits, c->signals, c->wakes, c->wakes ? (long long)c->first_wake : -1LL);
        if (n <= 0 || (size_t)n >= room-used) return 0;
        used += (size_t)n;
    }
    ++samples;
    previous = stages;
    old_video = video;
    old_audio = audio;
    final = closing;
    return used;
}
