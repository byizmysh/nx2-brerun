#ifndef IZ_SAVE_HISTORY_MENU_H
#define IZ_SAVE_HISTORY_MENU_H

#include "save_history.h"

typedef enum {
    HISTORY_NO_ACTION, HISTORY_SNAPSHOT, HISTORY_RESTORE, HISTORY_ACTIVATE, HISTORY_RENAME, HISTORY_EXPORT,
    HISTORY_PIN, HISTORY_UNPIN, HISTORY_RETENTION, HISTORY_CONFIRM_SNAPSHOT, HISTORY_DUPLICATE, HISTORY_ACTION_COUNT
} HistoryAction;

static const char *const history_action_name[HISTORY_ACTION_COUNT] = {
    "", "Create snapshot", "Restore a copy", "Use this slot on next launch", "Edit name", "Export to SD card",
    "Pin snapshot", "Unpin snapshot", "Automatic snapshot retention", "Confirm snapshot write", "Duplicate slot"
};
static const char *const history_action_detail[HISTORY_ACTION_COUNT] = {
    "", "Copy all profiles in the current slot and verify the copy", "Choose a free slot or confirm a pending card write",
    "Set this game's LayeredFS SD slot", "Give this slot or snapshot a name",
    "Export all profiles with a verified file list under /BreRun/exports",
    "Protect this snapshot from cleanup", "Allow this snapshot to follow the slot retention policy",
    "Choose how long to keep duplicate automatic snapshots", "Verify the selected snapshot and commit it to the card",
    "Copy saved profiles and shared data to a free slot"
};

static inline size_t history_actions(const IzSaveHistory *h, size_t index, HistoryAction rows[HISTORY_ACTION_COUNT]) {
    if (index >= h->count) return 0;
    if (h->items[index].unconfirmed) {
        rows[0] = HISTORY_CONFIRM_SNAPSHOT;
        return 1;
    }
    size_t n = 0;
    if (!h->items[index].name[0]) rows[n++] = HISTORY_SNAPSHOT;
    if (h->items[index].name[0]) rows[n++] = HISTORY_RESTORE;
    if (!h->items[index].name[0] && h->items[index].source == 0) rows[n++] = HISTORY_ACTIVATE;
    rows[n++] = HISTORY_RENAME;
    rows[n++] = HISTORY_EXPORT;
    if (h->items[index].name[0]) rows[n++] = h->items[index].pinned ? HISTORY_UNPIN : HISTORY_PIN;
    if (!h->items[index].name[0]) rows[n++] = HISTORY_DUPLICATE;
    rows[n++] = HISTORY_RETENTION;
    return n;
}
#endif
