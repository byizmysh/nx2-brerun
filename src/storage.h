#ifndef IZ_STORAGE_H
#define IZ_STORAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    IZ_STORAGE_SOURCE, IZ_STORAGE_IMPORT, IZ_STORAGE_PREPARED, IZ_STORAGE_MODS,
    IZ_STORAGE_LIVE, IZ_STORAGE_BACKUPS, IZ_STORAGE_EXPORTS, IZ_STORAGE_CACHE, IZ_STORAGE_GROUPS
} IzStorageGroup;
typedef struct { uint64_t bytes, files; bool incomplete; } IzStorageUsage;
typedef struct {
    IzStorageUsage groups[IZ_STORAGE_GROUPS];
    uint64_t available;
    bool free_known;
} IzStorageReport;

void iz_storage_measure(const char *self, uint64_t title, bool switch1, const char *source,
                        const char *imported, IzStorageReport *report, bool (*stop)(void *), void *context);
void iz_storage_inspect(const char *self, uint64_t title, bool switch1, const char *source,
                        const char *imported, IzStorageReport *report);
#endif
