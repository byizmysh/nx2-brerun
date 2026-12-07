// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../external_source.h"
#include "romfs_paths.h"
#include "upstream/lfs_run.h"

#ifdef __cplusplus
extern "C" {
#endif

// Run when preparing or handing off a launch. The check reads the installed
// files and queries the live host. Do not call it from a frame drawing loop.
// Observe a stable, known pair on SD. IZ2S fast7 is reported for diagnostics
// only. The observation grants no permission.
int iz_external_image_probe(IzPathHost *observed, bool *iz2s_fast7_on_sd);
int iz_external_image_check(IzPathHost *grant);
// Check the selected source while its reader is still open. External game
// folders with additional content that would be lost at handoff are refused.
int iz_external_image_layout(const IzExternalSource *src, const IzExternalGame *game, bool pc);
// Start with iz_paths_init. NULL endpoint means USB. A failed plan cannot
// be published. Local updates and loose overlays must be checked by the
// caller before choosing streaming, as they do not belong to this source.
int iz_external_image_plan(IzRomfsPaths *plan, IzPathHost *grant, const IzExternalGame *game, const char *endpoint);

#ifdef __cplusplus
}
#endif
