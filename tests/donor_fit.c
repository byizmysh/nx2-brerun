// SPDX-License-Identifier: GPL-2.0-or-later
#include "../src/layered/donor_fit.h"
#include <assert.h>
#include <string.h>

int main(void) {
    assert(iz_donor_memory_fit(0, 0, -1, -1) == IZ_DONOR_MEMORY_FITS);
    assert(iz_donor_memory_fit(4, 8, 4, 8) == IZ_DONOR_MEMORY_FITS);
    assert(iz_donor_memory_fit(4, 8, 4, 7) == IZ_DONOR_MEMORY_SMALL);
    assert(iz_donor_memory_fit(4, 8, 3, -1) == IZ_DONOR_MEMORY_SMALL);
    assert(iz_donor_memory_fit(4, 8, -1, 9) == IZ_DONOR_MEMORY_UNKNOWN);
    assert(iz_donor_memory_fit(0, 8, -1, 16) == IZ_DONOR_MEMORY_FITS);
    char s[128];
    BrDonorReading probe = {.attempted=1};
    assert(br_donor_summary(s,sizeof s,probe,2048,8192)==IZ_DONOR_MEMORY_UNKNOWN && strstr(s,"retry"));
    probe=(BrDonorReading){2048,4096,1,1};
    assert(br_donor_summary(s,sizeof s,probe,2048,8192)==IZ_DONOR_MEMORY_SMALL && strstr(s,"Stack") && strstr(s,"4 available / 8 KiB"));
    assert(br_donor_summary(s,sizeof s,probe,2049,4096)==IZ_DONOR_MEMORY_SMALL && strstr(s,"2049 B"));
    assert(br_donor_summary(s,sizeof s,probe,2048,4096)==IZ_DONOR_MEMORY_FITS);
    assert(br_donor_summary(s,sizeof s,probe,0,0)==IZ_DONOR_MEMORY_UNKNOWN);
    return 0;
}
