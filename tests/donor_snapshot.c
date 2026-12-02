// SPDX-License-Identifier: GPL-2.0-or-later
// Run from a temporary directory. Accepts no input files.
#include "../src/layered/upstream/donor_snapshot.h"
#include <assert.h>

static void word(uint8_t *p, uint32_t v) { memcpy(p, &v, sizeof v); }

int main(void) {
    const char *path = "cartridge.npdm";
    const uint64_t id = UINT64_C(0x0100000000010000);
    uint8_t input[0x110] = {0}, out[sizeof input];
    memcpy(input, "META", 4);
    word(input + 0x70, 0x80);
    word(input + 0x74, 0x80);
    word(input + 0x78, 0x100);
    word(input + 0x7c, 0x10);
    memcpy(input + 0x80, "ACI0", 4);
    memcpy(input + 0x90, &id, sizeof id);
    word(input + 0xa8, 0x40);
    word(input + 0xac, 3);
    memcpy(input + 0xc0, "\1ns", 3);
    DonorRevision first = {0, 0}, updated = {0, 65536}, partial = {UINT32_MAX, 65536};
    DonorRevision unknown = {UINT32_MAX, UINT32_MAX};

    assert(!donor_read_snapshot(path, out, sizeof out, id, first));
    assert(!donor_snapshot_valid(input, sizeof input - 1, id));
    assert(!donor_snapshot_valid(input, sizeof input, id + 1));
    input[0xc0] = 7;
    assert(!donor_snapshot_valid(input, sizeof input, id));
    input[0xc0] = 1;
    assert(donor_snapshot_valid(input, sizeof input, id));

    // Old diagnostic copies can be read when the catalogue has no version.
    assert(donor_store_file(path, input, sizeof input));
    assert(donor_read_snapshot(path, out, sizeof out, id, unknown) == sizeof out);
    assert(!donor_read_snapshot(path, out, sizeof out, id, first));
    donor_save_snapshot(path, input, sizeof input, id, first);
    assert(donor_read_snapshot(path, out, sizeof out, id, first) == sizeof out);
    assert(!donor_read_snapshot(path, out, sizeof out, id, updated));
    assert(!donor_read_snapshot(path, out, sizeof out, id + 1, first));
    assert(!donor_read_snapshot(path, out, sizeof out - 1, id, first));

    // Wrong-title writes and a damaged full read cannot replace the last known good copy.
    donor_save_snapshot(path, input, sizeof input, id + 1, updated);
    donor_save_snapshot(path, input, 32, id, updated);
    assert(donor_read_snapshot(path, out, sizeof out, id, first) == sizeof out);

    input[0x14] = 42;
    donor_save_snapshot(path, input, sizeof input, id, updated);
    assert(!donor_read_snapshot(path, out, sizeof out, id, first));
    assert(donor_read_snapshot(path, out, sizeof out, id, partial) == sizeof out && out[0x14] == 42);
    donor_save_snapshot(path, input, sizeof input, id, unknown);
    assert(donor_read_snapshot(path, out, sizeof out, id, updated) == sizeof out);

    // Interrupted FAT rename: both reads find the previous complete files.
    assert(rename(path, "cartridge.npdm.prev") == 0);
    assert(rename("cartridge.npdm.rev", "cartridge.npdm.rev.prev") == 0);
    assert(donor_read_snapshot(path, out, sizeof out, id, updated) == sizeof out);
    assert(donor_store_file(path, input, sizeof input));

    input[0x14] = 99;
    assert(donor_store_file(path, input, sizeof input));
    assert(!donor_read_snapshot(path, out, sizeof out, id, updated)); // old stamp
    donor_save_snapshot(path, input, sizeof input, id, unknown);     // repair interrupted publication
    assert(donor_read_snapshot(path, out, sizeof out, id, unknown) == sizeof out && out[0x14] == 99);
    assert(!donor_read_snapshot(path, out, sizeof out, id, updated));
    return 0;
}
