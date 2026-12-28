// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdatomic.h>
#include <stdint.h>
#include "library_cards.h"
#include "library_preferences.h"

enum { BR_LOCAL_SCAN=1, BR_LOCAL_PREVIEW, BR_LOCAL_APPLY, BR_LOCAL_BACKGROUND, BR_LOCAL_LIMIT=512 };
typedef struct {
    char name[256];
    bool folder, match;
} BrArtFile;
typedef struct {
    char subdir[512];
    BrArtFile *files;
    unsigned count;
    Cover preview;
    unsigned char *data;
    size_t size;
    uint64_t title;
    unsigned selected;
    bool wide;
} BrArtPicker;
void br_art_clear(BrArtPicker *picker);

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
    BrArtPicker *picker;
    char subdir[512];
    unsigned selected;
    bool not_found;
    BrArtBatch *batch;
} BrArtRequest;
void br_art_download(void *request);
