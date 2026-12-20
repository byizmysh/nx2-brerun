// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stddef.h>
#include <stdint.h>

// One Direct game per process. Game threads only publish scalar observations.
enum BrMovieEvent {
    BR_VIDEO_EVENTS, BR_AUDIO_EVENTS, BR_VIDEO_OUTPUT_REQUEST,
    BR_PLACEHOLDER_CONFIG, BR_PLACEHOLDER_START, BR_PLACEHOLDER_INPUT,
    BR_PLACEHOLDER_FRAME, BR_PLACEHOLDER_COPY, BR_MOVIE_EVENT_COUNT
};
void br_media_source(int folder, unsigned parts, unsigned packages);
void br_media_movie(enum BrMovieEvent event);
void br_media_first_call(const char *name);
void *br_media_audio(const char *name, void *target, int silent);
void br_media_read_begin(void);
void br_media_read_end(uint64_t wanted, uint64_t got, uint32_t rc, uint64_t ms);
// Called only by the existing log writer. Never waits for a game thread.
size_t br_media_sample(char *text, size_t room, uint64_t ms, uint32_t frames, int closing);

// Passively correlate the player's own decoder events with WaitAny results.
void *br_player_binding(const char *name, void *target);
size_t br_player_sample(char *text, size_t room, uint32_t frames, int closing);
int br_player_vp9(void);
// Live observations remain available after the bounded log summaries stop.
int br_movie_output_failed(void);
int br_player_output_stalled(void);
int br_media_audio_waiting(void);
