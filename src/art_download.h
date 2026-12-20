// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdatomic.h>
#include <stdint.h>
#include "library_cards.h"
#include "library_preferences.h"

typedef struct BrArtBatch {
    IzLibraryEntry *items;
    unsigned count;
    atomic_uint examined,saved;
    bool (*has_cover)(const struct BrArtBatch *,const IzLibraryEntry *);
    uint64_t generation;
    BrCards catalog;
    char cache[512],source[512];
} BrArtBatch;

typedef struct {
    char dir[512], title[128], code[6];
    uint64_t id, result;
    atomic_bool cancel, finished;
    const char *status;
    BrLibraryPrefs preferences;
    int local;
    bool not_found;
    BrArtBatch *batch;
} BrArtRequest;
void br_art_download(void *request);
