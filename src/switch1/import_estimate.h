// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

// The final IVFC level describes the virtual, patched RomFS. Its length
// need not fit inside the patch alone. An inner compression table needs
// the regular reader to determine the expanded size.
static bool iz_import_estimate(const uint8_t *code, uint64_t span, const uint8_t *data,
                               uint64_t *total, uint64_t *exefs) {
    uint64_t start, size, bytes, table, length;
    uint32_t levels;
    memcpy(&start, code+0x40, 8);
    memcpy(&size, code+0x48, 8);
    memcpy(&levels, data+0x14, 4);
    memcpy(&table, data+0x178, 8);
    memcpy(&length, data+0x180, 8);
    if (start > span || size < 16 || size > span-start || size > (96u << 20) ||
        memcmp(data+8, "IVFC", 4) || levels < 3 || levels > 7 || table || length) return false;
    memcpy(&bytes, data+0x20+0x18*(levels-2), 8);
    if (bytes < 80 || bytes > (UINT64_C(32) << 30)) return false;
    *exefs = size; // Includes the small PFS directory. An upper estimate only.
    *total = bytes + size;
    return true;
}
