// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdint.h>
#include "install_layout.h"
#include <string.h>

#define BR_RELEASE_ROOT "https://github.com/byizmysh/nx2-brerun/releases/"
#define BR_UPDATE_ROOT KAIHEN_APP_ROOT "/updates"
#define BR_ACTIVE_NRO KAIHEN_APP_ROOT "/nx2-brerun.nro"
#define BR_NRO_LIMIT (128u * 1024u * 1024u)
typedef enum { BR_QUERY, BR_INSPECT, BR_INSTALL, BR_PREVIEW, BR_FETCH } BrReleaseTask;
typedef enum { BR_READING, BR_DOWNLOADING, BR_WRITING, BR_VERIFYING, BR_SWITCHING, BR_COMMITTED } BrReleasePhase;

typedef struct {
    char version[16];
    unsigned char sha[32];
    uint64_t bytes;
} BrUpdate;

typedef struct {
    atomic_bool cancel, finished;
    atomic_int phase;
    atomic_uint_fast64_t done;
    BrReleaseTask task;
    char tag[24];
    const char *failure;
    BrUpdate offer;
} BrReleaseRequest;

bool br_release_newer(const char *candidate, const char *current);
bool br_release_manifest(const char *data, size_t n, BrUpdate *out);
void br_update_local(void *arg);
typedef const char *(*BrUpdateFetch)(BrReleaseRequest *,FILE *);
const char *br_update_remote(BrReleaseRequest *r, BrUpdateFetch fetch);
const char *br_release_metadata(BrReleaseRequest *r,const char *data,size_t bytes);
void br_update_online(void *arg);

// Accept only the project's stable release scheme (v1.1 or v1.0.1).
// This is display text only. Never follow a redirect or fetch executable data.
static inline bool br_release_tag(char out[24], long status,const char *url) {
    static const char prefix[]=BR_RELEASE_ROOT "tag/v";
    out[0]=0;
    if ((status!=301 && status!=302 && status!=303 && status!=307 && status!=308) ||
        !url || strncmp(url,prefix,sizeof prefix-1)) return false;
    const char *tag=url+(sizeof prefix-1);
    unsigned dots=0,digits=0;
    for (unsigned i=0;i<24;i++) {
        char c=tag[i];
        if (c>='0' && c<='9') {
            if (++digits>6) return false;
        } else if (c=='.' && digits && dots<2) {
            dots++;
            digits=0;
        } else if (!c && digits && dots) {
            memcpy(out,tag,i+1);
            return true;
        } else return false;
    }
    return false;
}
void br_release_check(void *arg);
