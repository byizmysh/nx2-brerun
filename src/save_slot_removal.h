// SPDX-License-Identifier: GPL-2.0-only
#ifndef IZ_SAVE_SLOT_REMOVAL_H
#define IZ_SAVE_SLOT_REMOVAL_H
#include <stdbool.h>
#include <stdint.h>
#include <time.h>

typedef enum {
    SLOT_IDLE, SLOT_CHECK, SLOT_CONFIRM, SLOT_DELETE, SLOT_REMOVED, SLOT_FAILED
} SaveSlotPhase;

typedef struct {
    SaveSlotPhase phase;
    uint64_t title, inode;
    time_t modified;
    unsigned number;
    bool direct;
    char path[512], problem[192], digest[65];
} SaveSlotRemoval;

static inline bool slot_job_pending(const SaveSlotRemoval *r) {
    return r->phase == SLOT_CHECK || r->phase == SLOT_DELETE;
}
#endif
