// SPDX-License-Identifier: GPL-2.0-or-later
#include "../src/layered/host_donor.h"

#include <assert.h>

static const uint64_t host = UINT64_C(0x0100001234567000);

static void check_identity_and_availability(void) {
    LfsPreview preview = {.donor = host, .bits = 64};
    assert(iz_host_donor_fits(host, 1, -1, &preview));
    assert(iz_host_donor_fits(host, 3, -1, &preview));
    assert(!iz_host_donor_fits(host, 2, -1, &preview));
    assert(!iz_host_donor_fits(host, 0, -1, &preview));
    assert(!iz_host_donor_fits(host + 0x1000, 1, -1, &preview));

    preview.donor = 0;
    assert(!iz_host_donor_fits(host, 1, -1, &preview));
    assert(!iz_host_donor_fits(0, 1, -1, &preview));
    preview.donor = UINT64_C(0x0400001234567000);
    assert(!iz_host_donor_fits(preview.donor, 1, -1, &preview));

    preview.donor = host;
    preview.card_out = 1;
    assert(!iz_host_donor_fits(host, 1, -1, &preview));
    preview.card_out = 0;
    preview.native_memory_small = 1;
    assert(!iz_host_donor_fits(host, 1, -1, &preview));
    preview.native_memory_small = 0;
    preview.services[0] = 'x';
    assert(!iz_host_donor_fits(host, 1, -1, &preview));
}

static void check_architecture(void) {
    LfsPreview preview = {.donor = host, .bits = 32};
    assert(!iz_host_donor_fits(host, 1, 0, &preview));
    assert(!iz_host_donor_fits(host, 3, 0, &preview));
    assert(iz_host_donor_fits(host, 4, 0, &preview));
    assert(!iz_host_donor_fits(host, 4, -1, &preview));

    preview.bits_unknown = 1;
    assert(!iz_host_donor_fits(host, 4, 0, &preview));
    preview.bits_unknown = 0;
    preview.bits = 64;
    assert(!iz_host_donor_fits(host, 4, 0, &preview));
    preview.bits = 0;
    assert(iz_host_donor_fits(host, 1, 0, &preview));
    assert(!iz_host_donor_fits(host, 4, 0, &preview));

    // lfs_preview does not populate bits for a permitted self donor.
    preview.self = 1;
    assert(iz_host_donor_fits(host, 1, 0, &preview));
    assert(iz_host_donor_fits(host, 4, 0, &preview));
    assert(!iz_host_donor_fits(host, 4, -1, &preview));
}

static void check_save_confirmation(void) {
    LfsPreview preview = {.donor = host, .bits = 64, .small = 1, .save_known = 1};
    assert(iz_host_donor_fits(host, 1, 0, &preview));
    preview.small = 2;
    preview.save_known = 0;
    assert(iz_host_donor_fits(host, 1, 0, &preview));
}

static void check_direct_sd_unknown_donor(void) {
    LfsPreview preview = {.donor = host, .sdsaves = 1};
    assert(iz_host_donor_fits(host, 1, -1, &preview));
    assert(iz_host_donor_fits(host, 3, -1, &preview));
    assert(!iz_host_donor_fits(host, 4, 0, &preview));
    assert(!iz_host_donor_fits(host, 2, -1, &preview));

    preview.sdsaves = 0;
    assert(iz_host_donor_fits(host, 1, -1, &preview));
    assert(iz_host_donor_fits(host, 3, -1, &preview));
    preview.sdsaves = 1;
    preview.bits = 32;
    assert(!iz_host_donor_fits(host, 1, -1, &preview));
    assert(!iz_host_donor_fits(host, 3, -1, &preview));
    preview.bits = 0;
    preview.card_out = 1;
    assert(!iz_host_donor_fits(host, 1, -1, &preview));
    preview.card_out = 0;
    preview.native_memory_small = 1;
    assert(!iz_host_donor_fits(host, 1, -1, &preview));
    preview.native_memory_small = 0;
    preview.services[0] = 'x';
    assert(!iz_host_donor_fits(host, 1, -1, &preview));
}

int main(void) {
    check_identity_and_availability();
    check_architecture();
    check_save_confirmation();
    check_direct_sd_unknown_donor();
    return 0;
}
