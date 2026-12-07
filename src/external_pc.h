// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "external_source.h"
#include "pc_reader.h"
#ifdef __cplusplus
extern "C" {
#endif
// The main thread holds a shared network reference for the worker lifetime.
// A single worker owns this source and all I/O. Pass an empty endpoint to
// discover a PC when browsing. Prepare games using the returned endpoint.
// Initialize *source to zero and close before reusing it for another session.
int iz_pc_source_open(IzExternalSource *source, const char *endpoint, bool (*cancel)(void *), void *ctx,
                      char resolved_endpoint[IZ_PC_HOST_CAP]);
void iz_pc_source_close(IzExternalSource *source);
#ifdef __cplusplus
}
#endif
