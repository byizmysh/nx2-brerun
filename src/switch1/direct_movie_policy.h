// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

// The previous log belongs to this title. Only a matching executable and
// host budget can opt in. The limit alone is never evidence of a fault.
typedef struct {
    unsigned remote_mib;
    bool same_build, texture, failed, audio_wait, stalled, playback, transferred, rejected;
} BrMovieHistory;

static inline bool br_movie_history(FILE *log, const char *build, BrMovieHistory *h) {
    *h = (BrMovieHistory){0};
    size_t len=build?strlen(build):0;
    if (!log || len<16 || len>64 || fseek(log, 0, SEEK_END)) return false;
    long size = ftell(log);
    if (size <= 0 || size > 512*1024 || fseek(log, 0, SEEK_SET)) return false;
    char line[544];
    while (fgets(line, sizeof line, log)) {
        if (!strchr(line, '\n')) return false;
        if (!strncmp(line,"[game] main: ",13)) {
            const char *id = strstr(line, ", build ");
            h->same_build = id && !strncmp(id+8, build, len) && id[8+len]==')';
        }
        if (!strncmp(line, "[nx2] memory for graphics ", 26)) {
            const char *n = strstr(line, "started over has ");
            if (n) sscanf(n, "started over has %u MB", &h->remote_mib);
        }
        if (strstr(line, "[movie] VP9 format=3 mode=2 methods=7ff ")) h->texture = true;
        if (h->texture && strstr(line, "type 229 command -1: kernel 0, result fa66f, from compat"))
            h->failed = true;
        if (h->texture && strstr(line, "[movie] VP9 SDK output FA66F")) h->failed = true;
        if (strstr(line,"[player] video-out ") && strstr(line," wakes=1 ")) h->stalled = true;
        if (strstr(line,"[player] video-format ") && strstr(line," wakes=1 ")) h->playback = true;
        if (strstr(line,"[media] state=no-start")) h->audio_wait = true;
        if (strstr(line,"[media] state=released")) h->playback = true;
        if (strstr(line,"[movie] VP9 transfer texture delivered")) h->transferred = true;
        if (strstr(line,"[movie] VP9 transfer failed") || strstr(line,"[media] state=read-error"))
            h->rejected = true;
    }
    return !ferror(log) && h->same_build && h->texture && !h->rejected && h->remote_mib &&
           ((h->transferred && h->playback) || (h->failed && h->audio_wait && h->stalled && !h->playback));
}

static inline bool br_movie_retry(unsigned prior_mib, uint64_t limit, uint64_t used) {
    return prior_mib && limit == ((uint64_t)prior_mib << 20) && used <= limit;
}
