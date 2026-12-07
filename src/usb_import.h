// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "external_source.h"

typedef void (*IzUsbImportProgress)(void *, uint64_t copied, uint64_t total);

bool iz_usb_dump_candidate(const char *name);
int iz_usb_import_dump(const IzExternalSource *, const char *folder, const char *name, uint64_t selected_bytes,
                       const char *games_dir, bool (*cancel)(void *), IzUsbImportProgress,
                       void *ctx, char destination[512]);
