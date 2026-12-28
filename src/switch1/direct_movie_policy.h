// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

// The previous log belongs to this title. Only a matching executable and
// host budget can opt in. The limit alone is never evidence of a fault.
typedef struct {
    unsigned remote_mib, retry_threads;
    bool oom;
    unsigned long long host;
    bool software, same_build, texture, failed, audio_wait, stalled, playback, transferred, rejected, complete;
} BrMovieHistory;

static inline bool br_movie_history(FILE *log, const char *build, BrMovieHistory *h) {
    *h = (BrMovieHistory){0};
    size_t len=build?strlen(build):0;
    if (!log || len<16 || len>64 || fseek(log, 0, SEEK_END)) return false;
    long size = ftell(log);
    if (size <= 0 || size > 512*1024 || fseek(log, 0, SEEK_SET)) return false;
    bool old_retry=false, acquired=false, saw_main=false;
    unsigned waits=0, workers=0;
    bool root_failed=false, sw_run=false, ram_selected=false, ram_failed=false, decoded=false;
    char line[544];
    while (fgets(line, sizeof line, log)) {
        if (!strchr(line, '\n')) return false;
        if (!strncmp(line,"[movie] host=",13)) {
            int used=0;
            if (h->host || sscanf(line,"[movie] host=%16llx%n",&h->host,&used)!=1 ||
                !used || !h->host || strcmp(line+used,"\n")) return false;
        }
        if (!strncmp(line,"[game] main: ",13)) {
            if (saw_main) return false;
            saw_main=true;
            const char *id = strstr(line, ", build ");
            h->same_build = id && !strncmp(id+8, build, len) && id[8+len]==')';
        }
        if (!strncmp(line, "[nx2] memory for graphics ", 26)) {
            const char *n = strstr(line, "started over has ");
            int used=0;
            if (h->remote_mib || !n || sscanf(n, "started over has %5u MB%n", &h->remote_mib,&used)!=1 ||
                !used || !h->remote_mib || h->remote_mib>16384) return false;
        }
        if (strstr(line, "[movie] VP9 format=3 mode=2 methods=7ff ")) {
            h->texture=true;
            // Older retries can have no SDK error: the player took a
            // synthetic index or EOS and never started its audio clock.
            unsigned budget=0;
            int used=0;
            if (sscanf(line,"[movie] VP9 format=3 mode=2 methods=7ff transfer=0 skip=1 previous=%5u MiB%n",
                       &budget,&used)==1 && used && !strcmp(line+used,"\n") &&
                budget && budget<=64 && budget==h->remote_mib) old_retry=true;
        }
        if (old_retry && (!strcmp(line,"[movie] VP9 startup first index acquired\n") ||
                          !strcmp(line,"[movie] VP9 startup EOS delivered\n"))) acquired=true;
        if (acquired && !strcmp(line,"[media] state=no-start\n")) ++waits;
        if (h->texture && strstr(line, "type 229 command -1: kernel 0, result fa66f, from compat"))
            h->failed = true;
        if (h->texture && strstr(line, "[movie] VP9 SDK output FA66F")) h->failed = true;
        if (h->texture && !strcmp(line,"[movie] VP9 SDK RAM selected\n")) ram_selected=true;
        if (ram_selected && !strcmp(line,"[movie] VP9 SDK output FA66F\n")) ram_failed=true;
        if (sw_run && !strcmp(line,"[movie] VP9 first software frame decoded\n")) decoded=true;
        if (strstr(line,"[player] video-out ") && strstr(line," wakes=1 ")) h->stalled = true;
        if (strstr(line,"[player] video-format ") && strstr(line," wakes=1 ")) h->playback = true;
        if (strstr(line,"[media] state=no-start")) h->audio_wait = true;
        if (strstr(line,"[media] state=released") || strstr(line,"[media] state=started")) h->playback = true;
        if (strstr(line,"[movie] VP9 transfer texture delivered")) h->transferred = true;
        // A failed second graphics bootstrap is distinct from a decode
        // failure. The SDK was restored and then reported its own error.
        if (h->texture && !strcmp(line,"[movie] VP9 setup gsvInitialize rc=200f3\n"))
            root_failed=true;
        if (!strcmp(line,"[movie] VP9 software retry after hardware FA66F\n")) {
            sw_run=true;
            workers=0;
        }
        if (sw_run && !strcmp(line,"[movie] VP9 decoder threads=3\n")) workers=3;
        if (sw_run && !strcmp(line,"[movie] VP9 decoder threads=2\n")) workers=2;
        if (sw_run && !strcmp(line,"[movie] VP9 decoder threads=1\n")) workers=1;
        if (sw_run && !strcmp(line,"[movie] VP9 reduced workers=2\n")) h->retry_threads=2;
        if (sw_run && !strcmp(line,"[movie] VP9 reduced workers=1\n")) h->retry_threads=1;
        // Only reduce a working decoder after a specific allocation error.
        // An unknown failure, or even the same failure at one worker, stops retries.
        if (workers>1 && decoded && h->transferred && h->playback && !h->oom &&
            (!strcmp(line,"[movie] VP9 transfer failed at software packet rc=fffffff4\n") ||
             !strcmp(line,"[movie] VP9 transfer failed at software picture rc=fffffff4\n"))) {
            h->oom=true;
            h->retry_threads=workers-1;
        } else if (strstr(line,"[movie] VP9 transfer failed") &&
            !(root_failed && h->remote_mib<=64 &&
              !strcmp(line,"[movie] VP9 transfer failed at setup rc=200f3, restoring SDK\n")))
            h->rejected=true;
        if (strstr(line,"[media] state=read-error")) h->rejected=true;
    }
    h->complete = !ferror(log) && h->same_build && h->texture && !h->rejected && h->remote_mib;
    // Never infer a decoder failure from a host limit or black screen.
    // Only playback with confirmed output can qualify for fewer workers.
    h->software=h->complete && h->host && h->remote_mib<=64 &&
        (sw_run ? (decoded && h->transferred && h->playback && !h->failed) :
         (ram_failed && h->failed && h->audio_wait && h->stalled && !h->playback && !h->transferred));
    return h->complete &&
           ((h->transferred && h->playback && (!sw_run || h->software)) ||
            (!h->playback && !h->transferred && !sw_run && (waits>=2 || (h->failed && h->audio_wait && h->stalled))));
}

static inline bool br_movie_retry(unsigned prior_mib, uint64_t limit, uint64_t used) {
    return prior_mib && limit == ((uint64_t)prior_mib << 20) && used <= limit;
}
