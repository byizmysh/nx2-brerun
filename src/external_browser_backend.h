// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "external_source.h"

#define IZ_EXTERNAL_USB_RESTART "USB did not confirm the end of the read. Close and reopen BreRun before retrying USB."

typedef enum { IZ_EXTERNAL_USB = 1, IZ_EXTERNAL_PC = 2 } IzExternalKind;

/* Successful PC scans return the numeric address and port actually used.
 * Reuse that address for prepare and launch, including after auto-discovery.
 * Functions return zero on success or a positive errno value. */
int iz_external_browse(IzExternalKind, const char *endpoint, bool (*cancelled)(void *),
                       bool (*found)(const IzExternalGame *, void *), IzExternalFileFound, void *ctx,
                       unsigned *invalid, char resolved_endpoint[22]);
int iz_external_read_options(IzExternalKind, const char *endpoint, const IzExternalGame *,
                             bool (*cancelled)(void *), void *ctx, IzExternalOptions *options);
int iz_external_prepare(IzExternalKind, const char *endpoint, IzExternalGame *,
                        bool (*cancelled)(void *), void *ctx, char *local_folder, size_t capacity);
int iz_external_prepare_measured(IzExternalKind, const char *endpoint, IzExternalGame *,
                                 bool (*cancelled)(void *), void *ctx, char *local_folder, size_t capacity,
                                 IzExternalSpeed *speed);
// Final read-only source check on a worker before starting a launch.
int iz_external_recheck_for_launch(IzExternalKind, const char *endpoint, const IzExternalGame *,
                                   const char *cache_home, bool (*cancelled)(void *), void *ctx);
