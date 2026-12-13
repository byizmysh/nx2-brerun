#ifndef IZ_SAVE_BACKUP_H
#define IZ_SAVE_BACKUP_H

#include <dirent.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <time.h>
bool iz_save_snapshot_publication(const char *path, const char *name, time_t *when);
/* An interrupted new snapshot keeps its internal flag until a committed
 * generation is recorded. Old snapshots without the flag remain readable. */
bool iz_save_snapshot_unconfirmed(const char *path);
bool iz_save_snapshot_name(const char *name);
/* Check the independent filesystem count while reading a profile directory. */
DIR *iz_open_save_directory(const char *path, uint64_t *remaining);
const struct dirent *iz_next_save_entry(DIR *dir, uint64_t *remaining, bool *complete);

enum { IZ_SAVE_BACKUP_LABEL_SIZE = 64 };
typedef enum {
    IZ_SAVE_BACKUP_DONE, IZ_SAVE_BACKUP_EMPTY, IZ_SAVE_BACKUP_ERROR, IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED,
    IZ_SAVE_BACKUP_INVALID_SNAPSHOT
} IzSaveBackupResult;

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
/* Find a recognized stage for the selected slot, or the first stage left for this game. */
bool iz_save_restore_work_left(const char *root, unsigned slot, IzSaveRestoreWork *out);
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

#endif
