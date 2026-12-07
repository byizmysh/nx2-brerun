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
// Transfer the owned cache file (or directory of numbered parts) by same-volume rename.
bool iz_prepared_stock_lookup(const char *home, const char *borrowed, const char *data, const char *save_slot,
                              bool *previous, char digest[65]);
bool iz_prepared_stock_space(const char *data);
bool iz_prepared_stock_move(const char *save_slot, bool previous, const char *digest, const char *title_directory,
                            bool returning);
#ifdef __cplusplus
}
#endif
