// SPDX-License-Identifier: GPL-2.0-only
#include "direct_media.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

// The game threads must not use newlib or wait for log I/O. All observations
// are process-wide. Multiple outputs can be active, so counts aren't a queue.
#define LOAD(x) __atomic_load_n(&(x), __ATOMIC_RELAXED)
#define STORE(x, v) __atomic_store_n(&(x), (v), __ATOMIC_RELAXED)
#define ADD(x, v) __atomic_add_fetch(&(x), (v), __ATOMIC_RELAXED)

// Position first milestones on the existing presentation counter, even when
// the whole sequence finishes between two writer polls. Zero is before the
// first present. UINT32_MAX means no observation.
extern uint32_t nx2_shown;
static uint32_t first_video = UINT32_MAX, first_copy = UINT32_MAX;
static uint32_t first_append = UINT32_MAX, first_return = UINT32_MAX;
static uint32_t first_start = UINT32_MAX, first_release = UINT32_MAX;

static void mark_first(uint32_t *field) {
    uint32_t missing = UINT32_MAX;
    if (LOAD(*field) == missing)
        __atomic_compare_exchange_n(field, &missing, LOAD(nx2_shown), 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED);
}

static struct {
    unsigned source, parts, packages;
    unsigned movie[BR_MOVIE_EVENT_COUNT];
    unsigned reads, finished, errors, slow;
    uint64_t bytes, longest_ms;
    unsigned bound, silent;
    unsigned appends, returned, accepted, first_append;
    unsigned starts, started, first_start, start_errors;
    unsigned polls, released;
} m;

void br_media_source(int folder, unsigned parts, unsigned packages) {
    STORE(m.parts, parts);
    STORE(m.packages, packages);
    STORE(m.source, folder ? 2 : 1);
}

void br_media_read_begin(void) { ADD(m.reads, 1); }

void br_media_read_end(uint64_t wanted, uint64_t got, uint32_t rc, uint64_t ms) {
    if (rc || got != wanted) ADD(m.errors, 1);
    ADD(m.bytes, got);
    if (ms >= 250) ADD(m.slow, 1);
    uint64_t prev = LOAD(m.longest_ms);
    while (ms > prev && !__atomic_compare_exchange_n(&m.longest_ms, &prev, ms, 0,
                                                       __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
    ADD(m.finished, 1);
}

void br_media_movie(enum BrMovieEvent event) {
    if (event == BR_VIDEO_EVENTS) mark_first(&first_video);
    if (event == BR_PLACEHOLDER_COPY) mark_first(&first_copy);
    if ((unsigned)event < BR_MOVIE_EVENT_COUNT) ADD(m.movie[event], 1);
}

void br_media_first_call(const char *name) {
    // An event request alone says nothing about whether a picture was ready.
    if (!strncmp(name, "_ZN5movie12VideoDecoder", sizeof("_ZN5movie12VideoDecoder") - 1)) {
        if (strstr(name, "ReadyEvent")) br_media_movie(BR_VIDEO_EVENTS);
        if (strstr(name, "AcquireOutputBufferIndex") || strstr(name, "GetOutputBufferE"))
            br_media_movie(BR_VIDEO_OUTPUT_REQUEST);
    } else if (!strncmp(name, "_ZN5movie12AudioDecoder", sizeof("_ZN5movie12AudioDecoder") - 1)
               && strstr(name, "ReadyEvent")) br_media_movie(BR_AUDIO_EVENTS);
}

// The runtime has already selected the target. Forward exactly once without
// touching buffer data, changing the result or creating additional events.
typedef int (*Append)(void *, void *);
typedef uint32_t (*Start)(void *);
typedef void *(*Release)(void *);
static Append real_append;
static Start real_start;
static Release real_release;

static int observe_append(void *out, void *buffer) {
    const unsigned id = ADD(m.appends, 1);
    if (id == 1) mark_first(&first_append);
    const int result = real_append(out, buffer);
    if (id == 1) {
        STORE(m.first_append, (unsigned)result);
        mark_first(&first_return);
    }
    if (result) ADD(m.accepted, 1);
    ADD(m.returned, 1);
    return result;
}

static uint32_t observe_start(void *out) {
    const unsigned id = ADD(m.starts, 1);
    if (id == 1) mark_first(&first_start);
    const uint32_t rc = real_start(out);
    if (id == 1) STORE(m.first_start, rc);
    if (rc) ADD(m.start_errors, 1);
    ADD(m.started, 1);
    return rc;
}

static void *observe_release(void *out) {
    ADD(m.polls, 1);
    void *result = real_release(out);
    if (result && ADD(m.released, 1) == 1) mark_first(&first_release);
    return result;
}

// Setup is single-threaded. Never replace a chosen target with a different
// module's binding. A missing import keeps the engine's resolution path.
void *br_media_audio(const char *name, void *target, int silent) {
    if (!target || strncmp(name, "_ZN2nn5audio", sizeof("_ZN2nn5audio")-1)) return target;
    unsigned bit;
    if (!strcmp(name, "_ZN2nn5audio20AppendAudioOutBufferEPNS0_8AudioOutEPNS0_14AudioOutBufferE")) {
        if (real_append && target != (void *)real_append) return target;
        if (!real_append) real_append = (Append)target;
        bit = 1;
        target = (void *)observe_append;
    } else if (!strcmp(name, "_ZN2nn5audio13StartAudioOutEPNS0_8AudioOutE")) {
        if (real_start && target != (void *)real_start) return target;
        if (!real_start) real_start = (Start)target;
        bit = 2;
        target = (void *)observe_start;
    } else if (!strcmp(name, "_ZN2nn5audio25GetReleasedAudioOutBufferEPNS0_8AudioOutE")) {
        if (real_release && target != (void *)real_release) return target;
        if (!real_release) real_release = (Release)target;
        bit = 4;
        target = (void *)observe_release;
    } else return target;
    __atomic_fetch_or(&m.bound, bit, __ATOMIC_RELAXED);
    if (silent) __atomic_fetch_or(&m.silent, bit, __ATOMIC_RELAXED);
    return target;
}

int br_media_audio_waiting(void) {
    return LOAD(m.source) && LOAD(m.movie[BR_VIDEO_EVENTS]) &&
           (LOAD(m.bound)&3)==3 && !(LOAD(m.silent)&3) && LOAD(m.accepted) &&
           !LOAD(m.starts) && !LOAD(m.released) && !LOAD(m.errors) &&
           !LOAD(m.movie[BR_PLACEHOLDER_COPY]);
}

static int64_t frame_number(uint32_t number) {
    return number == UINT32_MAX ? -1 : (int64_t)number;
}

// Writer-only state. Take a short series at launch, then only meaningful
// transitions (including late movies), and one last sample on a clean exit.
// The pause signal requires repeated observations and advancing presentation.
size_t br_media_sample(char *text, size_t room, uint64_t ms, uint32_t frames, int closing) {
    static uint64_t first_ms, last_ms;
    static unsigned samples, previous, prior_frames, final, seen_wait, had_append;
    const unsigned source = LOAD(m.source);
    if (!source || final || !text || !room) return 0;
    const unsigned finished = LOAD(m.finished), reads = LOAD(m.reads), errors = LOAD(m.errors);
    const unsigned accepted = LOAD(m.accepted), returned = LOAD(m.returned), appends = LOAD(m.appends);
    const unsigned started = LOAD(m.started), starts = LOAD(m.starts), start_errors = LOAD(m.start_errors);
    const unsigned released = LOAD(m.released), polls = LOAD(m.polls);
    const unsigned events = LOAD(m.movie[BR_VIDEO_EVENTS]), requests = LOAD(m.movie[BR_VIDEO_OUTPUT_REQUEST]);
    const unsigned configured = LOAD(m.movie[BR_PLACEHOLDER_CONFIG]), inputs = LOAD(m.movie[BR_PLACEHOLDER_INPUT]);
    const unsigned dark = LOAD(m.movie[BR_PLACEHOLDER_COPY]);
    if (!reads && !frames && !appends && !starts && !events && !configured) return 0;
    const unsigned flags = ((!!events) | (!!configured << 1) | (!!inputs << 2) | (!!dark << 3) |
        (!!appends << 4) | (!!returned << 5) | (!!accepted << 6) | (!!starts << 7) |
        (!!started << 8) | (!!released << 9) | (!!errors << 10) | (!!start_errors << 11) |
        (!!requests << 12) | (!!polls << 13) | (!!(reads > finished) << 14));
    const int advanced = samples && ms >= last_ms && ms - last_ms >= 1000 && frames > prior_frames;
    const int waiting = events && appends && !starts && (LOAD(m.bound) & 3) == 3;
    const int repeated = waiting && (seen_wait || (advanced && had_append));
    const char *state = "observing";
    if (errors) state = "read-error";
    else if (start_errors) state = "start-error";
    else if (dark) state = "placeholder";
    else if (started && released) state = "released";
    else if (started) state = "started";
    else if (repeated && !returned) state = "append-pending";
    else if (repeated && !accepted) state = "append-rejected";
    else if (repeated) state = "no-start";
    static const char *prior_state = "";
    if (!closing && (samples >= 24 || (samples >= 8 && flags == previous && !strcmp(prior_state, state)))) return 0;
    if (!samples) first_ms = ms;
    // Keep summary records short enough for the 64 KiB tail in Diagnostics.
    const int n = snprintf(text, room,
        "[media] +%" PRIu64 "ms presents=%u source=%s parts=%u packages=%u\n"
        "[media] rom reads=%u done=%u bytes=%" PRIu64 " errors=%u slow250=%u max_ms=%" PRIu64 "\n"
        "[media] video_events=%u audio_events=%u output_requests=%u placeholder_config=%u start=%u input=%u indices=%u copies=%u\n"
        "[media] audio bound=%x silent=%x append=%u returned=%u accepted=%u first=%x\n"
        "[media] start=%u returned=%u first_rc=%x errors=%u polls=%u released=%u\n"
        "[media] first_present_id video=%" PRId64 " append=%" PRId64 " return=%" PRId64
        " start=%" PRId64 " released=%" PRId64 " placeholder_copy=%" PRId64 "\n"
        "[media] state=%s\n",
        ms >= first_ms ? ms - first_ms : 0, frames, source == 2 ? "folder" : "archive",
        LOAD(m.parts), LOAD(m.packages), reads, finished, LOAD(m.bytes), errors, LOAD(m.slow), LOAD(m.longest_ms),
        events, LOAD(m.movie[BR_AUDIO_EVENTS]), requests, configured, LOAD(m.movie[BR_PLACEHOLDER_START]), inputs, LOAD(m.movie[BR_PLACEHOLDER_FRAME]), dark,
        LOAD(m.bound), LOAD(m.silent), appends, returned, accepted, LOAD(m.first_append),
        starts, started, LOAD(m.first_start), start_errors, polls, released,
        frame_number(LOAD(first_video)), frame_number(LOAD(first_append)), frame_number(LOAD(first_return)),
        frame_number(LOAD(first_start)), frame_number(LOAD(first_release)), frame_number(LOAD(first_copy)), state);
    if (n <= 0 || (size_t)n >= room) return 0;
    ++samples;
    had_append = appends != 0;
    seen_wait = repeated;
    previous = flags;
    prior_frames = frames;
    prior_state = state;
    last_ms = ms;
    final = closing;
    return (size_t)n;
}
