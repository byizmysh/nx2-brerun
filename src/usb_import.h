// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "external_source.h"

#include "nup.h"

typedef struct IzUsbDumpReader IzUsbDumpReader;
bool iz_usb_nup_candidate(const char *name);
int iz_usb_nup_reader_open(const IzExternalSource *src, const char *path, bool (*cancel)(void *),
                           void *user, IzUsbDumpReader **reader, NupSource *source);
void iz_usb_nup_reader_close(IzUsbDumpReader *reader);

typedef void (*IzUsbImportProgress)(void *, uint64_t copied, uint64_t total);

bool iz_usb_dump_candidate(const char *name);
int iz_usb_import_dump(const IzExternalSource *, const char *folder, const char *name, uint64_t selected_bytes,
                       const char *games_dir, bool (*cancel)(void *), IzUsbImportProgress,
                       void *ctx, char destination[512]);

bool iz_usb_mod_candidate(const char *name);
int iz_usb_copy_mod_archive(const IzExternalSource *, const char *folder, const char *name, uint64_t selected_bytes,
                            const char *data, bool (*cancel)(void *), IzUsbImportProgress, void *ctx);
