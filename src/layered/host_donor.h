#ifndef IZ_HOST_DONOR_H
#define IZ_HOST_DONOR_H

#include "../boot.h"
#include "upstream/lfs_run.h"

/* lfs_preview applies the title and address-space rules before returning a donor. */
static inline bool iz_host_donor_fits(uint64_t host_id, int kind, int aspace, const LfsPreview *preview) {
    if (iz_program_platform(host_id) != IZ_HOST_SWITCH1 || preview->donor != host_id ||
        preview->card_out || preview->native_memory_small || preview->services[0] || preview->bits_unknown)
        return false;
    if (kind == 4) return aspace >= 0 && (preview->self || preview->bits == 32);
    // The donor filter already accepted this host. An unreadable architecture
    // stays unknown on both save routes for 64-bit Switch software.
    return (kind == 1 || kind == 3) && (preview->self || preview->bits != 32);
}

#endif
