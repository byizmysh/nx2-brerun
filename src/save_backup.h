#ifndef IZ_SAVE_BACKUP_H
#define IZ_SAVE_BACKUP_H

#include <dirent.h>
#include <stdbool.h>
#ifndef __cplusplus
#include <stdatomic.h>
#endif
#include <stdint.h>
#include <stddef.h>
#include <time.h>
#ifndef __cplusplus
bool iz_save_deletion_digest(const char *tree, char digest[65], const atomic_bool *cancel);
#endif
bool iz_save_snapshot_publication(const char *path, const char *name, time_t *when);
/* An interrupted new snapshot keeps its internal flag until a committed
 * generation is recorded. Old snapshots without the flag remain readable. */
bool iz_save_snapshot_unconfirmed(const char *path);
bool iz_save_snapshot_name(const char *name);
bool iz_save_retired_snapshot_name(const char *name);
/* Check the independent filesystem count while reading a profile directory. */
DIR *iz_open_save_directory(const char *path, uint64_t *remaining);
const struct dirent *iz_next_save_entry(DIR *dir, uint64_t *remaining, bool *complete);

enum { IZ_SAVE_BACKUP_LABEL_SIZE = 64 };
typedef enum {
    IZ_SAVE_BACKUP_DONE, IZ_SAVE_BACKUP_EMPTY, IZ_SAVE_BACKUP_ERROR, IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED,
    IZ_SAVE_BACKUP_INVALID_SNAPSHOT, IZ_SAVE_BACKUP_NO_SLOT
} IzSaveBackupResult;

typedef struct {
    char stamp[20];
    unsigned slot;
    char profile[33]; /* Empty for a dated Direct backup. */
    time_t folder_time,shared_time;
    bool device, fresh;
} IzDirectBackup;
typedef struct {
    enum { IZ_DIRECT_BACKUP, IZ_DIRECT_LIST, IZ_DIRECT_RESTORE, IZ_DIRECT_DUPLICATE } mode;
    unsigned count, selected, target;
    IzDirectBackup *items;
    bool include_layered, offer;
} IzDirectBackups;
/* Initialize to zero. Release items after the worker finishes. */
IzSaveBackupResult iz_direct_list(const char *self, uint64_t title, IzDirectBackups *list);
IzSaveBackupResult iz_direct_duplicate(const char *self, uint64_t title, unsigned from, unsigned *to);
IzSaveBackupResult iz_direct_restore(const char *self, uint64_t title, const IzDirectBackup *item, unsigned slot);
IzSaveBackupResult iz_backup_saves(const char *self, uint64_t title, char label[IZ_SAVE_BACKUP_LABEL_SIZE]);
/* Import into a free slot, reusing an unchanged prepared copy when available. */
IzSaveBackupResult iz_import_save_slot(const char *source, const char *slot, const char (*users)[33], size_t count);
/* Detect an owned pending import, or verify its full profile set and commit it.
 * Confirmation never prepares or publishes a new slot. */
bool iz_import_save_pending(const char *source, const char *slot);
IzSaveBackupResult iz_confirm_import_save(const char *source, const char *slot, const char (*users)[33], size_t count);

/* Reuse a verified, complete restore or prepare a new copy if allow_copy is set.
 * Returned snapshots require a match to the digest recorded at publication.
 * PUBLISHED_UNCONFIRMED leaves the new slot in place when the final flush fails.
 * The optional retry name is set only for a verified copy left for a free slot. */
enum { IZ_RESTORE_NAME_SIZE = 16 };
IzSaveBackupResult iz_copy_save_accounts_new(const char *source, const char *root, const char *leaf, bool allow_copy,
                                            char retry_name[IZ_RESTORE_NAME_SIZE]);
/* Find matching publication records without reading the account data. A
 * confirmation verifies the original source and visible slot before flushing. */
unsigned iz_save_restore_confirmable(const char *source, const char *root);
IzSaveBackupResult iz_confirm_save_restore(const char *source, const char *root, unsigned slot);
typedef struct {
    char name[IZ_RESTORE_NAME_SIZE];
    unsigned slot;
} IzSaveRestoreWork;
/* Publication receipts remain until import/restore has finished its final flush. */
bool iz_save_slot_committed(const char *slot);
/* A complete scan returns true. A zero slot then means no recognized stage.
 * On a failed scan the caller must not infer that the slot can be deleted. */
bool iz_save_restore_scan(const char *root, unsigned slot, IzSaveRestoreWork *out);
/* Include a readable inventory of the profile files verified by path. */
IzSaveBackupResult iz_export_save_accounts_new(const char *source, const char *root, const char *leaf);

/* Zero keeps every generation. Nonzero policies protect unique, pinned,
 * named, manual, historical and recently created recovery points. */
unsigned iz_save_retention(const char *slot);
bool iz_save_set_retention(const char *slot, unsigned keep);

/* One verified History generation per confirmed return. A matching existing
 * generation is checked independently of the live slot. Reported space failures
 * set errno to ENOSPC. The cheap query only confirms the previous publication. */
IzSaveBackupResult iz_snapshot_returned_slot(const char *slot, uint64_t attempt, uint64_t nonce,
                                            char *out_path, size_t capacity);
bool iz_return_snapshot_published(const char *slot, uint64_t attempt, uint64_t nonce);

/* Immutable copy of account folders and native shared data before a direct-SD launch.
 * DONE and EMPTY permit launch. PUBLISHED_UNCONFIRMED returns the visible
 * snapshot path, with retention deferred. attempt must be filename-safe. */
IzSaveBackupResult iz_snapshot_layered_saves(const char *slot, const char *attempt,
                                            char *out_path, size_t capacity);
/* Reuse or confirm a matching automatic generation, or publish a matching
 * sealed staging copy. Otherwise prepare and commit a new snapshot. */
IzSaveBackupResult iz_prepare_prelaunch_snapshot(const char *slot, const char *attempt,
                                               char *out_path, size_t capacity, bool *reused);
/* Verify a visible, pending snapshot and commit its publication in place. */
IzSaveBackupResult iz_confirm_layered_snapshot(const char *slot, const char *name);

/* A BreRun SD export is bound to one title, LayeredFS slot and inventory digest. */
typedef struct {
    uint64_t title, bytes, blocks;
    unsigned count, index, profiles, slot;
    bool device, external, direct;
    char leaf[32], digest[65], users[8][33], root[512];
} IzSaveFolder;
IzSaveBackupResult iz_direct_probe(IzSaveFolder *folder,uint64_t block,bool *same);
IzSaveBackupResult iz_backup_direct_reviewed(const char *self,const IzSaveFolder *folder);
/* Check a live LayeredFS slot and the most recent verified export of that slot. */
IzSaveBackupResult iz_folder_probe(IzSaveFolder *folder,uint64_t block,bool *same);
bool iz_folder_select(IzSaveFolder *folder, uint64_t title, unsigned index);
bool iz_folder_inspect(IzSaveFolder *folder, uint64_t block);
bool iz_folder_copy(const IzSaveFolder *folder, const char *stage, bool verify);

/* Private tree for a read-only console save import. Both passes must finish
 * before the exclusive rename. The callback never receives the live slot. */
typedef bool (*IzStageHomeSave)(void *context,const char *stage,bool verify);
IzSaveBackupResult iz_save_stage_home(const char *data,unsigned number,bool direct,IzStageHomeSave pass,void *context);

#if !defined(__cplusplus) && (defined(__SWITCH__) || defined(BR_SAVE_ZIP))
bool iz_accept_save_zip(uint64_t title,const char *path,const atomic_bool *stop);
typedef struct {
    uint32_t address;
    uint16_t port;
    uint64_t token;
    char url[96];
    atomic_uint state;
} IzSaveDownload;
bool iz_share_export_usb(IzSaveDownload *http,const IzSaveFolder *folder,const atomic_bool *stop);
bool iz_download_export(IzSaveDownload *http,const IzSaveFolder *folder,const atomic_bool *stop);
#endif
#endif
