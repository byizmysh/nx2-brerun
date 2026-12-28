// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdbool.h>
#include <stdatomic.h>
#include <stdint.h>
#include "layered/upstream/lfs_run.h"

enum { BR_HEN_LIBS = 32, BR_HEN_PLUGINS = 64, BR_HEN_ROWS = 8, BR_HEN_PLUGIN_ROWS = 4 };
typedef enum {
    BR_HEN_UNCHECKED, BR_HEN_OK, BR_HEN_MISSING, BR_HEN_SIZE, BR_HEN_DIGEST, BR_HEN_IO
} BrHenCheck;

typedef struct {
    char name[96];
    uint64_t bytes;
    unsigned char hash[32];
    BrHenCheck check;
} BrHenLibrary;

typedef struct {
    char name[160], settings[96];
} BrHenPlugin;

typedef struct {
    LfsSupport live;
    char version[32], components[256];
    const char *manifest_error, *plugin_notice;
    unsigned libraries, matches, plugins;
    bool checked;
    BrHenLibrary lib[BR_HEN_LIBS];
    BrHenPlugin plugin[BR_HEN_PLUGINS];
} BrHenReport;

typedef struct {
    BrHenReport report;
    atomic_bool cancel, done;
    atomic_uint completed;
    IzPathHost grant;
    bool verify;
} BrHenRequest;

void br_hen_read(void *context);
