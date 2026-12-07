// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "external_source.h"
#ifdef __cplusplus
extern "C" {
#endif
// Cache a selection in an existing dedicated SD directory. Source.list and
// source.read run serially on the calling worker. Returns zero or errno.
// Output is a verified local game folder. It is empty on every error. Finish
// the existing launch/recovery journal before preparing another generation.
int iz_external_cache(const IzExternalSource *source, const char *remote_folder, uint64_t title, const char *cache_root,
                      char *out, size_t capacity);
#ifdef __cplusplus
}
#endif
