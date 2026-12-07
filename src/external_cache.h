// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "external_source.h"
#ifdef __cplusplus
extern "C" {
#endif
#define IZ_EXTERNAL_CACHE_PARENT "sdmc:/nx2-flow"
#define IZ_EXTERNAL_CACHE_PREFIX IZ_EXTERNAL_CACHE_PARENT "/.brerun-external-v1"
#ifdef IZ_BRERUN_TEST_INSTALL
#define IZ_EXTERNAL_CACHE_ROOT IZ_EXTERNAL_CACHE_PREFIX "-test"
#else
#define IZ_EXTERNAL_CACHE_ROOT IZ_EXTERNAL_CACHE_PREFIX
#endif
// Syntactic validation accepts only one of BreRun's two fixed cache roots,
// the requested title in canonical form and a SHA-256 generation name.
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
