#ifndef IZ_ARCHIVE_INVENTORY_H
#define IZ_ARCHIVE_INVENTORY_H

#include "library_cache.h"
#include <stddef.h>

typedef enum {
    IZ_ARCHIVE_INCOMPLETE,
    IZ_ARCHIVE_NEEDS_IMPORT,
    IZ_ARCHIVE_PREPARED,
    IZ_ARCHIVE_READY
} IzArchiveState;

typedef enum {
    IZ_ARCHIVE_EXCLUDED_UPDATE,
    IZ_ARCHIVE_EXCLUDED_DLC,
    IZ_ARCHIVE_EXCLUDED_DUPLICATE
} IzArchiveExclusion;

typedef struct {
    IzLibraryEntry entry;
    IzArchiveExclusion reason;
} IzArchiveExcluded;

size_t iz_content_inventory_collect(const IzLibraryEntry *entries, size_t count, size_t *indices, size_t capacity);
size_t iz_archive_inventory_collect(const IzLibraryEntry *entries, size_t count, size_t *indices, size_t capacity);
size_t iz_archive_inventory_excluded(const IzLibraryEntry *scanned, size_t scanned_count,
                                     const IzLibraryEntry *visible, size_t visible_count,
                                     IzArchiveExcluded *out, size_t capacity);
int iz_archive_inventory_root(const char *relative_path);
const char *iz_archive_inventory_format(const IzLibraryEntry *entry);
IzArchiveState iz_archive_inventory_state(const IzLibraryEntry *entry);
size_t iz_archive_inventory_move(size_t selected, size_t count, int delta);
size_t iz_archive_inventory_find(const IzLibraryEntry *visible, size_t visible_count,
                                 const IzArchiveExcluded *excluded, size_t excluded_count,
                                 const size_t *indices, size_t count, const char *path, size_t fallback);

#endif
