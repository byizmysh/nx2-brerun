#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "romfs_paths.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef bool (*IzPrepareStop)(void *);
typedef void (*IzPrepareNote)(void *, const char *);
bool iz_prepare_romfs(const char *home, const char *borrowed, const char *data, IzPrepareStop stop,
                      IzPrepareNote note, void *context, char *error, size_t room);
// Returns only a verified cache corresponding to the current source, update and saved mod order.
bool iz_prepared_romfs_plan(IzRomfsPaths *plan, uint64_t attempt, bool confirmed_paths, bool whole, bool skip_mods,
                            const char *home, const char *borrowed, const char *data);
#ifdef __cplusplus
}
#endif
