// SPDX-License-Identifier: GPL-2.0-or-later
#define _GNU_SOURCE
#include "external_image.h"
#include "../checked_file_io.h"

// Matching pairs shipped with Olmectron/nx2-flow v0.7.3. Both use the same
// RO and protocol 14. These hashes identify files on the card. The running
// process is separately confirmed by the user for its PID and protocol.
static const unsigned char official_hen[32] = {
    0xb4, 0x8f, 0xfe, 0xd0, 0xaf, 0x08, 0xee, 0x37, 0x2a, 0x6a, 0x17, 0xc1, 0x1c, 0x44, 0xa8, 0xa9,
    0x28, 0xa2, 0x27, 0xc0, 0xe2, 0xc9, 0x12, 0x62, 0x87, 0x84, 0x01, 0x26, 0x0b, 0x3e, 0x4a, 0xe9,
};
static const unsigned char autoloader_hen[32] = {
    0xdd, 0x5a, 0xda, 0x4b, 0xf8, 0xa3, 0x2e, 0x9a, 0x15, 0x38, 0x1d, 0xde, 0x63, 0xc5, 0xfd, 0x6e,
    0xcd, 0x33, 0x1e, 0xdb, 0x75, 0x6d, 0xdf, 0x83, 0xc2, 0x79, 0x10, 0xdb, 0xf3, 0xe2, 0xd2, 0x64,
};
static const unsigned char common_ro[32] = {
    0x8d, 0xab, 0x39, 0x01, 0x29, 0xb3, 0x9f, 0x6c, 0x37, 0x39, 0xc2, 0xc7, 0x43, 0x86, 0x30, 0x3f,
    0xc5, 0xbe, 0xcd, 0x3e, 0x55, 0x27, 0x22, 0x46, 0x9d, 0x75, 0xf4, 0x23, 0x65, 0xd6, 0xdc, 0xc8,
};

// Stock IZ2S 0.5.0-fast7. Its LayeredFS opens RomFS via the SD filesystem.
// Matching these files explains ENOTSUP and never authorizes external paths.
static const unsigned char iz2s_fast7_core[32] = {
    0x2e, 0xef, 0x70, 0x1a, 0x8e, 0x05, 0xdb, 0x19, 0x42, 0x8f, 0xf2, 0xd2, 0x36, 0x7d, 0x88, 0xea,
    0x40, 0x1c, 0x5d, 0x69, 0xda, 0x25, 0xe7, 0xc9, 0x07, 0xb7, 0x5d, 0x90, 0xd9, 0x58, 0xa3, 0x72,
};
static const unsigned char iz2s_fast7_ro[32] = {
    0xe2, 0x6f, 0xf8, 0x24, 0x57, 0xc9, 0xff, 0x34, 0xd8, 0x50, 0x64, 0xd8, 0xbf, 0xf3, 0x81, 0x20,
    0x61, 0x65, 0xd5, 0xa1, 0xd0, 0xd3, 0xd3, 0x4c, 0x3d, 0xbf, 0xf5, 0xbc, 0xed, 0x4a, 0x5f, 0x45,
};

static bool matches_file(const char *path, uint64_t size, const unsigned char expected[32]) {
    struct stat status;
    unsigned char hash[32];
    return !lstat(path, &status) && S_ISREG(status.st_mode) && (uint64_t)status.st_size == size &&
           hash_file(path, size, hash) && !memcmp(hash, expected, sizeof hash);
}

static bool stock_iz2s_fast7(void) {
    return matches_file("sdmc:/iz2s/core/bin/core/main", 233389, iz2s_fast7_core) &&
           matches_file("sdmc:/iz2s/core/bin/ro/main", 44396, iz2s_fast7_ro);
}

static int check_pair_files(void) {
    const char *hen = "sdmc:/kaihen/bin/hen/main", *ro = "sdmc:/kaihen/bin/ro/main";
    struct stat st;
    if (lstat(hen, &st) || !S_ISREG(st.st_mode)) return ENOTSUP;
    const unsigned char *expected = st.st_size == 276772 ? official_hen : st.st_size == 277044 ? autoloader_hen : NULL;
    return expected && matches_file(hen, st.st_size, expected) && matches_file(ro, 44373, common_ro) ? 0 : ENOTSUP;
}

static int observe_pair(IzPathHost *grant, IzPathHost *observed, bool *iz2s_fast7_on_sd) {
    *observed = (IzPathHost){0};
    LfsSupport live = iz_path_observe(grant);
    if (grant && !live.confirmed_paths) return EACCES;
    const IzPathHost before = iz_path_host(&live);
    if (!before.pid || before.protocol != 14) return ENOTSUP;
    const int rc = check_pair_files();
    const bool fast7 = rc == ENOTSUP && iz2s_fast7_on_sd && stock_iz2s_fast7();
    live = iz_path_observe(grant);
    if (grant && !live.confirmed_paths) return EACCES;
    if (!iz_path_same_host(before, iz_path_host(&live))) return ESTALE;
    if (!rc) *observed = before;
    if (iz2s_fast7_on_sd) *iz2s_fast7_on_sd = fast7;
    return rc;
}

int iz_external_image_probe(IzPathHost *observed, bool *iz2s_fast7_on_sd) {
    if (iz2s_fast7_on_sd) *iz2s_fast7_on_sd = false;
    return observed ? observe_pair(NULL, observed, iz2s_fast7_on_sd) : EINVAL;
}

int iz_external_image_check(IzPathHost *grant) {
    IzPathHost observed;
    return grant ? observe_pair(grant, &observed, NULL) : EACCES;
}
