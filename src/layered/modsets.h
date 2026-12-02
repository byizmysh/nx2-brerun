#pragma once
#include <stddef.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

// Visits RomFS roots in overlay order. The fallback is used when no named sets are selected.
typedef bool (*IzVisitModDir)(void *context, const char *path, bool flat);
int iz_modsets_visit(const char *data, const char *fallback, IzVisitModDir visit, void *context,
                     char *error, size_t capacity);
// Returns the number of explicitly enabled sets, or -1 on a settings read error.
int iz_modsets_enabled(const char *data);

// The menu thread owns the editor. Opening it always reloads the selection from disk.
bool iz_modsets_edit(const char *data);
int iz_modsets_count(void);
const char *iz_modset_name(int row);
bool iz_modset_selected(int row);
bool iz_modset_missing(int row);
void iz_modset_toggle(int row);
bool iz_modsets_save(void);
#ifdef __cplusplus
}
#endif
