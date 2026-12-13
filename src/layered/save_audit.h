// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef IZ_DONOR_SAVE_AUDIT_H
#define IZ_DONOR_SAVE_AUDIT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    IZ_DONOR_AUDIT_ERROR = -1,
    IZ_DONOR_AUDIT_SAME = 0,
    IZ_DONOR_AUDIT_CHANGED = 1,
    IZ_DONOR_AUDIT_EMPTY_ACCOUNT = 2, // Still a change and a recovery warning.
} IzDonorAuditResult;

/* Fingerprints logical files/directories of the donor's User-space saves.
 * System saves are only opened with fsOpenReadOnlySaveDataFileSystem.
 * Evidence is written exclusively to the supplied SD slot, once per attempt.
 * Run with the game closed. Does not compare raw save images or journals. */
bool iz_donor_save_audit_before(const char *slot, uint64_t donor, uint64_t attempt,
                               char *error, size_t capacity);
IzDonorAuditResult iz_donor_save_audit_after(const char *slot, uint64_t donor, uint64_t attempt,
                                           char *detail, size_t capacity);

#endif
