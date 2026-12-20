#include "../install_layout.h"
#ifndef IZ_LAYERED_BRIDGE_H
#define IZ_LAYERED_BRIDGE_H

#include "../storage_verify.h"
#include "../external_source.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "upstream/lfs_run.h"

enum { IZ_DONOR_AUTO, IZ_DONOR_CURRENT, IZ_DONOR_RANDOM, IZ_DONOR_TITLE };
enum { IZ_LAYERED_AUTO, IZ_LAYERED_DIRECT, IZ_LAYERED_ENABLED };
#define IZ_SWITCH_STAGE_ROOT IZ_SHARED_DATA "/native-switch"

typedef struct {
    uint64_t title, save, journal, bytes;
    int kind, aspace;
    unsigned romfs_parts;  // 0 for a whole file or a loose tree
    char name[128], version[32], nup_index[65];
} IzLayeredMetadata;

typedef struct {
    uint64_t title, bytes;
    char name[128];
    bool selects_user, arm32;
} IzLayeredArchiveEntry;

typedef struct {
    uint64_t title, bytes;
    char folder[34], name[128];
} IzSwitchCopy;

typedef struct {
    bool running, finished, cancelled, romfs_mismatch;
    uint64_t done, total;
    char stage[128], error[384], recovery[512];
} IzLayeredProgress;

typedef struct {
    bool present, verified;
    unsigned count;
    uint64_t bytes; /* apparent bytes of files; excludes filesystem allocation overhead */
    char path[768];
} IzNupOrphan;

typedef enum { IZ_STANDIN_AUTO, IZ_STANDIN_ON, IZ_STANDIN_OFF } IzStandinPreference;

typedef struct {
    uint64_t donor;
    unsigned mode, method, slot, self_slot;
    bool whole, ask, self, ngc, sdsaves, overlay32;
    IzStandinPreference standin;
    unsigned gpu_mib;  // Zero selects automatic graphics memory.
    bool pinned_donor;  // An explicit Switch 2 choice made in the current donor menu.
    bool slot_selected; // Preserve a chosen LayeredFS number even when the slot is empty.
} IzLayeredSettings;

static inline uint64_t iz_layered_configured_donor(const IzLayeredSettings *settings, bool switch1, uint64_t host) {
    if (settings->mode == IZ_DONOR_TITLE) return settings->donor;
    /* Current Title may resolve an Edition's live Program ID to its installed base application. */
    return settings->mode == IZ_DONOR_CURRENT && !switch1 && (host >> 56) != 4 ? host : 0;
}

static inline bool iz_layered_donor_is_self(uint64_t donor, uint64_t title) {
    return donor && title && ((donor ^ title) & ~UINT64_C(0xfff)) == 0;
}

#ifdef __cplusplus
extern "C" {
#endif
int iz_layered_external_options_metadata(const IzExternalSource *, const IzExternalGame *, IzExternalOptions *);
bool iz_layered_external_folder(const char *cache, const IzExternalGame *game, IzLayeredMetadata *metadata);
bool iz_layered_split_image(const char *path, uint64_t *size);
bool iz_layered_check_romfs(const char *folder, const char *romfs_source, const IzLayeredMetadata *metadata);
bool iz_layered_folder(const char *path, IzLayeredMetadata *metadata);
bool iz_layered_switch_folder(const char *path, const char *romfs_source, IzLayeredMetadata *metadata);
/* A rollback-compatible receipt for newly prepared ExeFS files. Legacy folders have no receipt. */
bool iz_layered_inventory_publish(const char *path, char *error, size_t error_size);
bool iz_layered_inventory_verify(const char *path, char *error, size_t error_size);
bool iz_layered_incomplete_preparation(const char *path);
/* Resolve the recorded input of a completed NUP preparation, while its source still exists. */
bool iz_layered_source_nup(const char *folder, uint64_t title, char *out, size_t capacity);
bool iz_layered_prepared_nup(const char *source, const char *folder, uint64_t title, IzLayeredMetadata *metadata);
typedef bool (*IzNupCancel)(void *context);
bool iz_layered_check_nup(const char *source, const char *destination, uint64_t title, uint64_t *bytes,
                          IzNupCancel cancelled, void *context, char *error, size_t error_size);
bool iz_layered_start_checked_nup(const char *source, const char *destination, uint64_t title, uint64_t bytes,
                                  IzNupCancel cancelled, void *context, char *error, size_t error_size);
bool iz_layered_verify_nup_romfs(const char *source, const char *folder, uint64_t title, char *error, size_t error_size);
bool iz_layered_romfs_blocked(const char *folder);
void iz_layered_remember_nup_damage(const char *folder);
bool iz_layered_nup_rebuildable(const char *source, const char *folder, uint64_t title);
bool iz_layered_retain_damaged_nup(const char *source, const char *folder, uint64_t title,
                                  char *retained, size_t capacity, char *error, size_t error_size);
bool iz_layered_verify_nup_duplicate(const char *source, const char *root, uint64_t title, const char *index);
bool iz_layered_nup_target(const char *source, const char *root, uint64_t title, char *out, size_t capacity);
bool iz_layered_nup_copy_ready(const char *root, uint64_t title, const char *index);
bool iz_layered_finish_nup(const char *source, const char *destination, uint64_t title, char *error, size_t error_size);
bool iz_layered_recoverable_nup(const char *source, const char *destination, uint64_t title);
bool iz_layered_retire_published_nup(const char *source, const char *destination, uint64_t title,
                                    char *retained_path, size_t retained_size,
                                    char *error, size_t error_size);
bool iz_layered_previous_switch(const char *keep, uint64_t keep_title, IzSwitchCopy *);
bool iz_layered_replace_switch(const char *folder, IzStorageProgress progress, void *context);
bool iz_layered_switch_pinned(uint64_t title);
bool iz_layered_set_switch_pinned(uint64_t title, bool pinned);
bool iz_layered_archive(const char *path);
struct IzSwitchArchive;
int iz_layered_stream_games(const char *path, const char *keys, IzLayeredArchiveEntry *titles, size_t capacity,
                            char *error, size_t error_size, struct IzSwitchArchive *stream);
int iz_layered_archive_games(const char *path, const char *keys, IzLayeredArchiveEntry *titles, size_t capacity,
                            char *error, size_t error_size);
bool iz_layered_switch_size(const char *path, uint64_t romfs_size, uint64_t *bytes);
bool iz_layered_free_space(uint64_t *bytes);
bool iz_layered_nup_orphan(const char *destination, IzNupOrphan *result);
/* Move one verified interrupted preparation to a retained folder outside the
   active work prefix, preserving every file for inspection and retry. */
bool iz_layered_retire_nup_orphan(const char *source, const char *destination, uint64_t title,
                                 char *retained_path, size_t retained_size,
                                 char *error, size_t error_size);
/* Prepare an existing NUP as a new LayeredFS folder. Planning validates the
   source, title, destination and required free space without changing files. */
bool iz_layered_plan_nup(const char *source, const char *destination, uint64_t title,
                         uint64_t *bytes, char *error, size_t error_size);
bool iz_layered_unpack_nup(const char *source, const char *destination, uint64_t title,
                           char *error, size_t error_size);
bool iz_layered_unpack(const char *path, const char *destination, const char *keys, uint64_t selected_title,
                       char *error, size_t error_size);
bool iz_layered_usb_archive_ready(const char *source, const char *destination, uint64_t game_title);
bool iz_layered_copy_usb_romfs(const char *source, const char *destination, const IzLayeredMetadata *,
                               char *error, size_t error_size);
bool iz_layered_recover_archive(const char *path, const char *destination, const char *keys, uint64_t selected_title,
                                 const char *confirmed, char *error, size_t error_size);
bool iz_layered_stage_switch(const char *imported, const char *destination, uint64_t title, uint64_t romfs_size,
                             const char *name, const char *replace, uint64_t reclaim, uint64_t fresh, char *error, size_t error_size);
bool iz_layered_recover_switch(const char *imported, const char *destination, uint64_t title, uint64_t romfs_size,
                               const char *name, const char *replace, uint64_t reclaim, const char *confirmed,
                               char *error, size_t error_size);
void iz_layered_poll(IzLayeredProgress *progress);
void iz_layered_cancel(void);
void iz_layered_clear(void);
void iz_layered_stop(void);
typedef enum { IZ_CONFIG_ERROR = -1, IZ_CONFIG_MISSING, IZ_CONFIG_READY } IzLayeredConfigStatus;
IzLayeredConfigStatus iz_layered_settings_load(const char *directory, IzLayeredSettings *settings);
bool iz_layered_settings_read(const char *directory, IzLayeredSettings *settings);
bool iz_layered_settings_write(const char *directory, const IzLayeredSettings *settings);
uint64_t iz_layered_slot_size(const char *path);
#ifdef __cplusplus
}
#endif

#endif
