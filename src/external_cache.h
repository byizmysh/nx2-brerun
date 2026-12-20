// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "external_source.h"
#include "install_layout.h"
#include <string.h>
#include <strings.h>
#ifdef __cplusplus
extern "C" {
#endif
#define IZ_EXTERNAL_CACHE_PARENT KAIHEN_APP_ROOT
#define IZ_EXTERNAL_CACHE_ROOT IZ_EXTERNAL_CACHE_PARENT "/.brerun-external-v1"
static inline bool iz_external_cache_contains(const char *path) {
    const size_t n = sizeof IZ_EXTERNAL_CACHE_ROOT - 1;
    return !strncasecmp(path, IZ_EXTERNAL_CACHE_ROOT, n) && (!path[n] || path[n] == '/');
}
// Validate the canonical title and SHA-256 generation name.
bool iz_external_cache_path(const char *home, uint64_t title);
// Revalidate the local inventory, file contents and NPDM without the source.
int iz_external_cache_verify(const char *home, uint64_t title);
// Compare the current source inventory and bytes to the selected SD generation. Read-only.
int iz_external_cache_matches_source(const IzExternalSource *, const char *remote, const char *home, uint64_t title);
// Cache a selection in an existing dedicated SD directory. Source.list and
// source.read run serially on the calling worker. Returns zero or errno.
// Output is a verified local game folder. It is empty on every error. Finish
// the existing launch/recovery journal before preparing another generation.
int iz_external_cache_cancellable(const IzExternalSource *source, const char *remote_folder, uint64_t title,
                                  const char *cache_root, char *out, size_t capacity, bool (*cancelled)(void *), void *ctx);
int iz_external_cache(const IzExternalSource *source, const char *remote_folder, uint64_t title, const char *cache_root,
                      char *out, size_t capacity);
#ifdef __cplusplus
}
#endif
