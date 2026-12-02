// SPDX-License-Identifier: GPL-2.0-or-later
#include "../src/layered/donor_fit.h"
#include <assert.h>

int main(void) {
    assert(iz_donor_memory_fit(0, 0, -1, -1) == IZ_DONOR_MEMORY_FITS);
    assert(iz_donor_memory_fit(4, 8, 4, 8) == IZ_DONOR_MEMORY_FITS);
    assert(iz_donor_memory_fit(4, 8, 4, 7) == IZ_DONOR_MEMORY_SMALL);
    assert(iz_donor_memory_fit(4, 8, 3, -1) == IZ_DONOR_MEMORY_SMALL);
    assert(iz_donor_memory_fit(4, 8, -1, 9) == IZ_DONOR_MEMORY_UNKNOWN);
    assert(iz_donor_memory_fit(0, 8, -1, 16) == IZ_DONOR_MEMORY_FITS);
    return 0;
}
