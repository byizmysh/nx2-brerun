// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "save_history.h"
#include <stdatomic.h>

// Only a positively identified Switch 2 Edition P1 shares the application's
// save namespace. Keep the actual program ID in the game card and launcher.
static inline uint64_t br_save_title(uint64_t id,bool nup,bool edition) {
    return nup && edition && (id>>56)==4 && (id&0xfff)==1 ? id-1 : id;
}

typedef enum {
    BR_HOME_LOOKUP, BR_HOME_COPY, BR_HOME_VERIFY, BR_HOME_COMMIT
} BrHomePhase;
typedef struct {
    atomic_bool stop;
    atomic_uint phase;
    atomic_uint_fast64_t total, done;
    unsigned slot, accounts;
    bool device;
    const char *error;
} BrHomeSave;

IzSaveBackupResult br_home_import(const char *self,IzSaveHistoryGame game,BrHomeSave *job);
// Review this exact validated WebDAV export even if a newer one exists.
#define BR_HOME_NAMED_EXPORT UINT32_MAX
/* Review and publication run on the same worker as Copy from HOME. */
IzSaveBackupResult br_folder_import(const char *self,IzSaveHistoryGame game,BrHomeSave *job,
                                    IzSaveFolder *folder,unsigned index,bool review);

typedef struct {
    uint64_t title;
    unsigned slot;
    bool direct;
    char root[IZ_HISTORY_PATH], digest[65];
} BrBackupItem;
typedef struct {
    uint64_t *titles;
    size_t games, count, skipped, written, direct;
    uint64_t bytes;
    BrBackupItem *items;
} BrBackupBatch;

void br_batch_clear(BrBackupBatch *batch);
IzSaveBackupResult br_batch_backup(const char *self,BrHomeSave *job,BrBackupBatch *batch,bool review);
