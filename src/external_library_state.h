// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <string.h>
#include <strings.h>
#include "external_browser_backend.h"
#include "layered/external_image.h"
#include "layered/bridge.h"

typedef struct {
    char *name;
    uint64_t bytes;
    bool directory;
} UsbFileRow;

typedef struct {
    UsbFileRow *rows;
    size_t count, capacity;
} UsbDirectory;

typedef enum {
    USB_FILE_COPY, USB_FILE_PLAY_NUP, USB_FILE_PREPARE_SWITCH, USB_FILE_INSTALL_ROMFS,
    USB_FILE_REMOVE_UNFINISHED, USB_FILE_IMPORT_MOD
} UsbFileAction;

static inline bool usb_install_to_sd(UsbFileAction action) {
    return action == USB_FILE_PREPARE_SWITCH || action == USB_FILE_INSTALL_ROMFS;
}

typedef enum {
    USB_PREPARE_EXISTING, USB_PREPARE_ARCHIVE, USB_PREPARE_SPACE, USB_PREPARE_READ,
    USB_PREPARE_UNPACK, USB_PREPARE_WRITE, USB_PREPARE_FLUSH, USB_PREPARE_VERIFY, USB_PREPARE_COMMIT,
    USB_PREPARE_SD_SPACE, USB_PREPARE_SD_EXEFS, USB_PREPARE_SD_WRITE, USB_PREPARE_SD_FLUSH, USB_PREPARE_SD_VERIFY
} UsbPreparePhase;

typedef struct {
    Thread thread;
    atomic_bool cancelled, finished, mod_installing;
    IzExternalKind kind;
    bool preparing, options_only, needs_grant, grant_confirmed, checked_host, restore_sleep;
    bool iz2s_fast7_on_sd;
    bool show_all_files, has_usb_exefs, has_usb_romfs, mod_picker, mod_saved;
    uint64_t mod_program;
    char mod_data[512], mod_message[256];
    UsbFileAction file_action;
    char prep_app[512], prep_confirmation[512];
    IzLayeredProgress prep_result;
    int startup_account;
    IzPathHost grant, observed;
    IzExternalSpeed speed;
    IzExternalOptions options;
    char endpoint[22], resolved[22], local_folder[512];
    char usb_volume[96];
    char file_path[IZ_EXT_PATH], copy_name[256];
    uint64_t copy_bytes;
    _Atomic uint64_t copied, copy_total, prepare_bytes_per_second, prepare_activity_tick;
    atomic_int prepare_phase;
    uint64_t rate_at, rate_bytes;
    UsbDirectory files;
    IzExternalGame chosen, *items;
    size_t count, capacity;
    unsigned invalid;
    int collect_error, result;
} ExternalLibraryJob;

typedef struct {
    uint64_t title, bytes, npdm_bytes;
    unsigned parts;
    int kind;
    char folder[IZ_EXT_PATH], endpoint[22];
} ExternalLibraryFocus;

enum { LIBRARY_SOURCE_SD, LIBRARY_SOURCE_USB, LIBRARY_SOURCE_PC, LIBRARY_SOURCE_FILES, LIBRARY_SOURCE_USB_FILES, LIBRARY_SOURCE_COUNT };

typedef struct {
    unsigned source_row, invalid;
    IzExternalKind kind;
    bool rescan, watch_attempted, watching, sd_changed, delete_confirmation;
    bool show_all_files, has_usb_game, usb_disconnected;
    bool mod_picker, mod_changed, mod_return;
    uint64_t mod_program;
    char mod_data[512], mod_game[256], mod_focus[96];
    uint64_t next_watch;
    char pc_address[22], resolved[22], message[256];
    char usb_volume[96];
    char installed_game[512];
    // A nonempty absolute path selects the USB file browser.
    char file_path[IZ_EXT_PATH], file_focus[IZ_EXT_PATH], prep_confirmation[512];
    uint64_t file_focus_bytes;
    bool file_focus_directory;
    UsbDirectory files, archives;
    size_t file_selected;
    ExternalLibraryJob *job, *review;
    IzExternalGame *items;
    size_t count, selected;
    ExternalLibraryFocus focus[3];
    char last_scan[3][80];
} ExternalLibrary;

static inline size_t external_total(const ExternalLibrary *ext) {
    return ext->count + ext->archives.count;
}

static inline const char *usb_archive_name(const UsbFileRow *row) {
    const char *slash = strrchr(row->name, '/');
    return slash ? slash + 1 : row->name;
}

static inline bool br_external_image(const char *name) {
#ifdef IZ_DIRECT_ENGINE
    size_t n = strlen(name);
    return n > 4 && (!strcasecmp(name+n-4, ".nsp") || !strcasecmp(name+n-4, ".xci"));
#else
    (void)name;
    return false;
#endif
}

static inline bool br_external_prepared(const IzExternalGame *game) {
#ifdef IZ_DIRECT_ENGINE
    return (game->title >> 56) == 1 && (game->kind == 1 || game->kind == 4);
#else
    (void)game;
    return false;
#endif
}
