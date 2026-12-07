// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "external_browser_backend.h"
#include "layered/external_image.h"

typedef struct {
    char *name;
    uint64_t bytes;
    bool directory;
} UsbFileRow;

typedef struct {
    UsbFileRow *rows;
    size_t count, capacity;
} UsbDirectory;

typedef struct {
    Thread thread;
    atomic_bool cancelled, finished;
    IzExternalKind kind;
    bool preparing, options_only, needs_grant, grant_confirmed, checked_host, play_nup;
    int startup_account;
    IzPathHost grant, observed;
    IzExternalSpeed speed;
    IzExternalOptions options;
    char endpoint[22], resolved[22], local_folder[512];
    char file_path[IZ_EXT_PATH], copy_name[256];
    uint64_t copy_bytes;
    _Atomic uint64_t copied, copy_total;
    UsbDirectory files;
    IzExternalGame chosen, *items;
    size_t count, capacity;
    unsigned invalid;
    int collect_error, result;
} ExternalLibraryJob;

typedef struct {
    uint64_t title;
    char folder[IZ_EXT_PATH], endpoint[22];
} ExternalLibraryFocus;

enum { LIBRARY_SOURCE_SD, LIBRARY_SOURCE_USB, LIBRARY_SOURCE_PC, LIBRARY_SOURCE_FILES, LIBRARY_SOURCE_USB_FILES, LIBRARY_SOURCE_COUNT };

typedef struct {
    unsigned source_row, invalid;
    IzExternalKind kind;
    bool rescan, watch_attempted, watching, sd_changed;
    uint64_t next_watch;
    char pc_address[22], resolved[22], message[256];
    // A nonempty absolute path selects the USB file browser.
    char file_path[IZ_EXT_PATH], file_focus[IZ_EXT_PATH];
    UsbDirectory files;
    size_t file_selected;
    ExternalLibraryJob *job, *review;
    IzExternalGame *items;
    size_t count, selected;
    ExternalLibraryFocus focus[3];
} ExternalLibrary;
