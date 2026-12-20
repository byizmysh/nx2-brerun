#ifndef IZ_SWITCH_ARCHIVE_H
#define IZ_SWITCH_ARCHIVE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { IZ_ARCHIVE_PATH_CAP = 512 };
enum { IZ_XCI_HEAD_OFFSET = 0x100, IZ_XCI_HEADER_BYTES = 0x138, IZ_XCI_PREFIX_BYTES = 0x1000 };

typedef enum { IZ_ARCHIVE_NONE, IZ_ARCHIVE_NSZ, IZ_ARCHIVE_NSP, IZ_ARCHIVE_XCI } IzArchiveKind;

typedef struct IzSwitchArchive IzSwitchArchive;
typedef bool (*IzArchiveVisitor)(void *ctx, const char *name, uint64_t offset, uint64_t size);

/* Classify a staged NSO or the main module already read during import. Returns -1 if unreadable. */
int64_t iz_switch_main_word(FILE *file, uint64_t size);
IzArchiveKind iz_archive_kind(const char *path, size_t *name_length);
bool iz_archive_first(const char *path);
/* Resolve the name of a whole archive or its first part. 1 found, 0 absent, -1 unreadable or missing the first part. */
int iz_archive_find(const char *name, char path[IZ_ARCHIVE_PATH_CAP]);
enum { IZ_UPDATE_LIMIT = 64 };
typedef struct {
    char path[IZ_ARCHIVE_PATH_CAP];
    uint32_t revision_hint;
    unsigned priority;
    bool enabled, incomplete;
} IzUpdateRow;
typedef struct {
    uint64_t member; // A game within a shared XCI, or zero for a standalone archive.
    unsigned count, active; // active is one-based, zero means base game
    bool default_on;
    IzUpdateRow rows[IZ_UPDATE_LIMIT];
} IzUpdateList;

bool iz_archive_updates_for(const char *source, uint64_t member, IzUpdateList *list);
int iz_archive_resolve_for(const char *source, uint64_t member, char path[IZ_ARCHIVE_PATH_CAP], bool inspect, bool *enabled);
bool iz_archive_updates(const char *source, IzUpdateList *list);
bool iz_archive_toggle_group(const char *source, const IzUpdateList *list, uint64_t mask, bool only);
bool iz_archive_toggle_update(const char *source, const IzUpdateList *list, unsigned row, bool only);
int iz_archive_find_update(const char *source, char path[IZ_ARCHIVE_PATH_CAP]);
/* Unfiltered discovery for the UI; import and launch use the selection above. */
int iz_archive_find_update_source(const char *source, char path[IZ_ARCHIVE_PATH_CAP]);
int iz_archive_inspect_update(const char *source, const char *selected, char path[IZ_ARCHIVE_PATH_CAP]);
bool iz_archive_updates_enabled(const char *source, bool *enabled);
bool iz_archive_set_updates_enabled(const char *source, bool enabled);
bool iz_archive_copy_update_settings_for(uint64_t member,const char *from,const char *to,const char *old_patch,const char *new_patch);
bool iz_archive_copy_update_settings(const char *from,const char *to,const char *old_patch,const char *new_patch);
bool iz_archive_check_xci(bool (*read)(void *, uint64_t, void *, size_t), void *context, uint64_t size);
/* Secure partition files, with offsets relative to the complete dump. Names
   are valid only during the call. Discard partial results on failure. */
bool iz_archive_parse_xci(bool (*read)(void *, uint64_t, void *, size_t), void *source, uint64_t size,
                          IzArchiveVisitor visit, void *target);
bool iz_archive_visit_xci(IzSwitchArchive *archive, IzArchiveVisitor visit, void *ctx);
bool iz_archive_check_pfs0(bool (*read)(void *, uint64_t, void *, size_t), void *context, uint64_t size);
bool iz_switch_save_allocation_read(const char *folder, uint64_t *size, uint64_t *journal);
void iz_switch_save_allocation_cache(const char *folder, uint64_t size, uint64_t journal);
bool iz_archive_open(IzSwitchArchive *archive, const char *path);
void iz_archive_close(IzSwitchArchive *archive);
IzSwitchArchive *iz_archive_create(const char *path);
void iz_archive_destroy(IzSwitchArchive *archive);
bool iz_archive_read(IzSwitchArchive *archive, uint64_t offset, void *data, size_t bytes);
uint64_t iz_archive_size(const IzSwitchArchive *archive);
uint64_t iz_archive_layout_stamp(const IzSwitchArchive *archive);
unsigned iz_archive_part_count(const IzSwitchArchive *archive);
uint64_t iz_archive_part_end(const IzSwitchArchive *archive, unsigned part);

#ifdef __cplusplus
}
#endif
#endif
