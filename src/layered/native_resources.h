// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Persistent journal modes. In mode 3 only the guest file is set aside.
enum { IZ_NATIVE_DONOR_DEFAULTS = 3 };
typedef struct {
    unsigned mode; // 1 replace, 2 create, 3 set aside without a replacement
    uint32_t previous, replacement; // Checksums of the two owned files
} IzNativeResourceEdit;

bool iz_native_resource_descriptor_valid(const uint8_t *native, size_t size, uint64_t donor);
// Takes an exact-title descriptor read from the native filesystem. An explicit graphics setting
// may lower its field. All automatic edits only grow memory allowances. The title ID and both policy sections are immutable.
bool iz_native_resource_sizes(uint8_t *native, size_t size, uint64_t donor, uint32_t srs, uint32_t stack, uint32_t gpu, bool exact_gpu);
// NULL and size zero request the donor's own descriptor, with no staged override.
bool iz_native_resource_plan(const char *stage, const uint8_t *native, size_t size, IzNativeResourceEdit *edit);
bool iz_native_resource_apply(const char *stage, const uint8_t *native, size_t size, const IzNativeResourceEdit *edit);
bool iz_native_resource_restore(const char *stage, const IzNativeResourceEdit *edit);
