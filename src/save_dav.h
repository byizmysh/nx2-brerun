// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "save_backup.h"

typedef enum { DAV_IDLE, DAV_LIST, DAV_UPLOAD, DAV_FETCH, DAV_QUEUE } BrDavAction;
enum { DAV_NAME_SIZE=114, DAV_MAX_FILES=1024 };
typedef struct {
    char endpoint[448];
    const char *self;
    bool automatic;
    char (*names)[DAV_NAME_SIZE];
    unsigned count,index;
    atomic_uint phase;
} BrSaveDav;

// The preview retains only the endpoint. Credentials are read again for the transfer.
bool br_dav_endpoint(BrSaveDav *dav);
void br_dav_clear(BrSaveDav *dav);
const char *br_dav_run(BrSaveDav *dav, BrDavAction action, uint64_t title,
                       IzSaveFolder *folder, const atomic_bool *stop);

// Pass slot 0 only at Switch 1 handoff to resolve the saved Direct choice.
bool br_dav_mark_direct(const char *self,uint64_t title,unsigned slot);
bool br_dav_queue_due(const char *self);
const char *br_dav_queue(BrSaveDav *dav,bool online,const atomic_bool *stop);
