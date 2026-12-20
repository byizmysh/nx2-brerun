// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "switch_archive.h"

typedef struct BrNspRequest {
    uint64_t title, bytes;
    uint32_t version;
    bool patch;
    unsigned char header[32];
    size_t header_size;
    void *context;
    bool (*write)(void *, const void *, size_t);
} BrNspRequest;

typedef struct {
    char source[512], target[512], first[512];
    uint64_t size, stamp, result_stamp;
    unsigned char sample[32], result_sample[32];
    BrNspRequest package;
    bool split, existing, verified;
} BrNspFile;

// Only originals expanded and read back during this operation are offered.
// A named NSP update may also have been copied to match the new base name.
static inline bool br_nsp_original(const BrNspFile *f) {
    return f->verified && !f->existing && f->target[0] &&
        iz_archive_kind(f->source,NULL)==IZ_ARCHIVE_NSZ;
}

typedef struct {
    BrNspFile game, update;
    uint64_t required, available, member;
    bool space_known, writing, finished, manage;
    char error[256];
} BrNspPlan;

typedef bool (*BrNspProgress)(void *,const char *,uint64_t,uint64_t);
bool iz_switch1_nsp_stream(const char *source,const char *keys,BrNspRequest *request,char error[256]);
bool br_nsp_plan(BrNspPlan *plan,const char *source,const char *update,uint64_t title,const char *keys);
bool br_nsp_write(BrNspPlan *plan,const char *keys,BrNspProgress progress,void *context);
bool br_nsp_remove_source(BrNspPlan *plan);
