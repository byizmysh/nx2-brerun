// SPDX-License-Identifier: GPL-2.0-only
// Built only into the legacy renderer. Reserve its tables before splitting
// the heap, so neither the guest, malloc nor the tail released to the kernel
// can use these pages. No allocation hooks or per-draw setup are needed.
#include <stdint.h>
#include <string.h>

typedef struct {
    Tex textures[TEXS];
    Prog programs[PROGS];
} BrLegacyTables;
static BrLegacyTables *br_legacy_tables;

int br_claim_legacy_tables(uint8_t **address, uint64_t *available) {
    const uintptr_t start = (uintptr_t)*address;
    const uintptr_t alignment = _Alignof(BrLegacyTables);
    const uintptr_t pad = (-start) & (alignment - 1);
    const uint64_t bytes = pad + sizeof(BrLegacyTables);
    // Even a menu-only run needs a working allocator if the override is tiny.
    if (br_legacy_tables || !start || *available > UINTPTR_MAX - start ||
        *available < bytes + (32ull << 20)) return 0;
    br_legacy_tables = (BrLegacyTables *)(*address + pad);
    *address += bytes;
    *available -= bytes;
    memset(br_legacy_tables, 0, sizeof(*br_legacy_tables));
    return 1;
}

int br_legacy_tables_ready(void) { return br_legacy_tables != NULL; }

#define texs (br_legacy_tables->textures)
#define progs (br_legacy_tables->programs)
