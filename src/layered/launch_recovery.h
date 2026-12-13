#pragma once
#include "../diagnostic_log.h"
#include <stddef.h>
#include <stdint.h>

typedef enum {
    IZ_RECOVERY_LEGACY,
    IZ_RECOVERY_UNCONFIRMED,
    IZ_RECOVERY_STAGED,
    IZ_RECOVERY_RESTORING,
    IZ_RECOVERY_ROLLING_BACK,
    IZ_RECOVERY_INCOMPLETE,
    IZ_RECOVERY_ROLLBACK_INCOMPLETE,
    IZ_RECOVERY_RESTORED,
    IZ_RECOVERY_ROLLED_BACK,
    IZ_RECOVERY_WARNING,
    IZ_RECOVERY_ROLLBACK_WARNING
} IzRecoveryPhase;

// Verification uses the report's fixed header and its original directory. A missing
// or incomplete receipt never promotes a journal or a host event to a success.
IzRecoveryPhase iz_read_recovery(const char *report_path, const char *report, uint64_t game, char *detail,
                                 size_t room);
const char *iz_recovery_description(IzRecoveryPhase phase);
typedef int (*IzStartupFaultReader)(char *, size_t, int64_t, int64_t);
bool iz_native_startup_note(const char *slot, uint64_t game, uint64_t attempt, uint64_t nonce,
                            uint64_t donor, uint64_t program, int64_t now, IzStartupFaultReader reader,
                            char *note, size_t room);
bool iz_review_native_startup(const char *path, uint64_t game, IzDiagnosticLog *view,
                              int64_t now, IzStartupFaultReader reader);
struct IzTitleDataCandidates;
/* Keep the selected folder's report if present. A fallback must have one
 * unambiguous original report for this title in the other data folders. */
bool iz_locate_last_launch_report(const struct IzTitleDataCandidates *folders, uint64_t game,
                                  char *path, size_t capacity, const char **error);
void iz_record_recovery(const char *slot, uint64_t game, uint64_t attempt, uint64_t nonce, uint64_t donor,
                        uint64_t program, bool direct, IzRecoveryPhase phase, const char *detail);
// Match the journal's original slot directory and attempt, even after the displayed report changes.
bool iz_launch_rollback_recorded(const char *slot, uint64_t game, uint64_t attempt, uint64_t nonce,
                                 uint64_t donor, uint64_t program);

void iz_append_launch_recovery(const char *report_path, uint64_t game, IzDiagnosticLog *view);
