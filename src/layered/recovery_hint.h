// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "file_return.h"
#include <stdio.h>
#include <string.h>

// Preserve the last failure separately from the mutable game selection and
// live host probe. These hints never decide whether recovery may proceed.
typedef struct {
    const char *title, *action;
    char reason[512];
} BrRecoveryHint;

static inline const char *br_recovery_title(const BrRecoveryHint *h) {
    return h->title ? h->title : "Donor recovery pending";
}
static inline const char *br_recovery_action(const BrRecoveryHint *h) {
    return h->action ? h->action : "Close the donor, then press A to retry. Y opens the last restore log.";
}
static inline BrRecoveryHint br_recovery_hint(const char *reason) {
    BrRecoveryHint h = {0};
    if (!reason || !*reason) return h;
    snprintf(h.reason, sizeof h.reason, "%s", reason);
    // Match only known messages. For unknown failures show the original text
    // in Details rather than assuming that a save or a game file was lost.
    static const struct { const char *match, *title, *action; } hints[] = {
        {IZ_RECOVERY_DONOR_OPEN, "Donor still open", "Close the previous game from HOME with X. Reopen BreRun to resume."},
        {"Reopen the launcher that last used", "Other launcher", "Close the donor. Reopen the launcher that last used it, then return to BreRun."},
        {"Two recovery records", "Recovery conflict", "Keep both records. Close the donor and check both launchers before retrying."},
        {"claim the same donor", "Recovery conflict", "Close the donor and reopen the launcher that started the game. Keep both records."},
        {"both present", "Recovery conflict", "Two records are pending. Keep both copies and press X to review the records."},
        {"records changed", "Record changed", "Close the donor. Press X to review the new records before retrying."},
        {"Checking the recovery record", "Check microSD", "Keep all copies. Check the microSD and press X to review the recovery record."},
        {"journal could not be read", "Check microSD", "Keep all copies. Check the microSD and press X to review the recovery record."},
        {"check the LayeredFS recovery", "Check microSD", "Keep all copies. Check the microSD, then reopen BreRun."},
        {"LayeredFS available", "Check host", "Close the donor. Open BreRun with a host that supports LayeredFS."},
        {"start the LayeredFS task", "Task unavailable", "Close the donor and reopen BreRun. X shows the task error code."},
        {"split RomFS", "Split files pending", "Keep the original parts together. Check the microSD before retrying."},
        {"File recovery paused", "File return paused", "Keep both copies. Press X to check the affected game folder."},
        {"system save changed", "Save changed", "Keep the system save and SD copy. Press Y to review the restore log."},
        {"Returning the donor saves", "Save return paused", "Keep all save backups. Close the donor and press Y to review the restore log."},
        {"Returning the original donor", "Donor folder pending", "Keep both folders. Close the donor and press Y to check the restore log."},
        {"Returning the game files", "File return paused", "Keep both folders. Close the donor and press Y to review the restore log."},
        {"Checking the original donor", "Check donor files", "Keep the donor closed. Press Y to review the files in the restore log."},
        {"flush the completed", "Check microSD", "The last write could not be confirmed. Keep all copies and check the microSD."},
        {"clear the recovery journal", "Record still pending", "The recovery record could not be cleared. Keep all copies and check the microSD."},
        {"Direct-save hooks failed", "Check SD saves", "Save hooks failed. Keep the save backup and press X for the last result."},
        {"direct-save", "Check SD saves", "Game files returned. Keep the save backup and press X for the last result."},
        {"Game files restored", "Check donor saves", "Game files returned. Keep the donor audit files. Press X for the last result."},
        {"language", "Language pending", "Keep the original language files. Check the microSD and press X for details."}
    };
    for (size_t i=0; i<sizeof hints/sizeof *hints; ++i) {
        if (!strstr(reason,hints[i].match)) continue;
        h.title=hints[i].title;
        h.action=hints[i].action;
        break;
    }
    return h;
}

static inline bool br_recovery_append(const BrRecoveryHint *h, char *out, size_t room) {
    if (!out || !room) return false;
    if (!h->reason[0]) return true;
    const char *end=memchr(out,0,room);
    if (!end) return false;
    size_t used=(size_t)(end-out);
    int n=snprintf(out+used, room-used, "\nLast BreRun attempt\n%s\n", h->reason);
    return n>0 && (size_t)n<room-used;
}
