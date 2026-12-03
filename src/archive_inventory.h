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

size_t iz_archive_inventory_collect(const IzLibraryEntry *entries, size_t count, size_t *indices, size_t capacity);
int iz_archive_inventory_root(const char *relative_path);
const char *iz_archive_inventory_format(const IzLibraryEntry *entry);
IzArchiveState iz_archive_inventory_state(const IzLibraryEntry *entry);
size_t iz_archive_inventory_move(size_t selected, size_t count, int delta);

#endif
