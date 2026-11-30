#ifndef IZ_SWITCH_ARCHIVE_H
#define IZ_SWITCH_ARCHIVE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { IZ_ARCHIVE_PATH_CAP = 512 };

typedef enum { IZ_ARCHIVE_NONE, IZ_ARCHIVE_NSZ, IZ_ARCHIVE_NSP, IZ_ARCHIVE_XCI } IzArchiveKind;

typedef struct IzSwitchArchive IzSwitchArchive;

IzArchiveKind iz_archive_kind(const char *path, size_t *name_length);
bool iz_archive_first(const char *path);
/* Resolve the name of a whole archive or its first part. 1 found, 0 absent, -1 unreadable or missing the first part. */
int iz_archive_find(const char *name, char path[IZ_ARCHIVE_PATH_CAP]);
int iz_archive_find_update(const char *source, char path[IZ_ARCHIVE_PATH_CAP]);
bool iz_switch_save_allocation_read(const char *folder, uint64_t *size, uint64_t *journal);
void iz_switch_save_allocation_cache(const char *folder, uint64_t size, uint64_t journal);
bool iz_archive_open(IzSwitchArchive *archive, const char *path);
void iz_archive_close(IzSwitchArchive *archive);
IzSwitchArchive *iz_archive_create(const char *path);
void iz_archive_destroy(IzSwitchArchive *archive);
bool iz_archive_read(IzSwitchArchive *archive, uint64_t offset, void *data, size_t bytes);
uint64_t iz_archive_size(const IzSwitchArchive *archive);

#ifdef __cplusplus
}
#endif
#endif
