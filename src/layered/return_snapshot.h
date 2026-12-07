#pragma once
#include "../save_backup.h"

typedef struct {
    char report[512];
    uint64_t game, attempt, nonce;
    unsigned slot;
    bool legacy_slot;
} IzReturnSnapshot;

bool iz_return_snapshot_offer(const char *report_path, uint64_t game, IzReturnSnapshot *out);
bool iz_take_return_snapshot_offer(IzReturnSnapshot *out);
IzSaveBackupResult iz_commit_return_snapshot(const IzReturnSnapshot *request, char *message, size_t room);

// The recovery worker passes a candidate to the foreground UI only after all
// applicable journals have been resolved. Consumers recheck the SD records.
bool iz_return_snapshot_from_slot(const char *slot, uint64_t game, uint64_t attempt, uint64_t nonce,
                                  IzReturnSnapshot *out);
void iz_queue_return_snapshot(const IzReturnSnapshot *offer);
