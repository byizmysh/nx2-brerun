// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "save_history.h"
#include <stdatomic.h>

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
