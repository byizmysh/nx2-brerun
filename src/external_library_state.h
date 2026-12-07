// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "external_browser_backend.h"
#include "layered/external_image.h"

typedef struct {
    Thread thread;
    atomic_bool cancelled, finished;
    IzExternalKind kind;
    bool preparing, options_only, needs_grant, grant_confirmed, checked_host;
    IzPathHost grant, observed;
    IzExternalSpeed speed;
    IzExternalOptions options;
    char endpoint[22], resolved[22], local_folder[512];
    IzExternalGame chosen, *items;
    size_t count, capacity;
    unsigned invalid;
    int collect_error, result;
} ExternalLibraryJob;

typedef struct {
    uint64_t title;
    char folder[IZ_EXT_PATH], endpoint[22];
} ExternalLibraryFocus;

enum { LIBRARY_SOURCE_SD, LIBRARY_SOURCE_USB, LIBRARY_SOURCE_PC, LIBRARY_SOURCE_FILES, LIBRARY_SOURCE_COUNT };

typedef struct {
    unsigned source_row, invalid;
    IzExternalKind kind;
    bool rescan, watch_attempted, watching;
    uint64_t next_watch;
    char pc_address[22], resolved[22], message[256];
    ExternalLibraryJob *job, *review;
    IzExternalGame *items;
    size_t count, selected;
    ExternalLibraryFocus focus[3];
} ExternalLibrary;
