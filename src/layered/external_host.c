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

static int check_pair_files(void) {
    const char *hen = "sdmc:/kaihen/bin/hen/main", *ro = "sdmc:/kaihen/bin/ro/main";
    struct stat st;
    unsigned char hash[32];
    if (lstat(hen, &st) || !S_ISREG(st.st_mode)) return ENOTSUP;
    const unsigned char *expected = st.st_size == 276772 ? official_hen : st.st_size == 277044 ? autoloader_hen : NULL;
    if (!expected || !hash_file(hen, st.st_size, hash) || memcmp(hash, expected, sizeof hash)) return ENOTSUP;
    if (lstat(ro, &st) || !S_ISREG(st.st_mode) || st.st_size != 44373 ||
        !hash_file(ro, st.st_size, hash) || memcmp(hash, common_ro, sizeof hash)) return ENOTSUP;
    return 0;
}

static int observe_pair(IzPathHost *grant, IzPathHost *observed) {
    *observed = (IzPathHost){0};
    LfsSupport live = iz_path_observe(grant);
    if (grant && !live.confirmed_paths) return EACCES;
    const IzPathHost before = iz_path_host(&live);
    if (!before.pid || before.protocol != 14) return ENOTSUP;
    int rc = check_pair_files();
    live = iz_path_observe(grant);
    if (grant && !live.confirmed_paths) return EACCES;
    if (!iz_path_same_host(before, iz_path_host(&live))) return ESTALE;
    if (!rc) *observed = before;
    return rc;
}

int iz_external_image_probe(IzPathHost *observed) {
    return observed ? observe_pair(NULL, observed) : EINVAL;
}

int iz_external_image_check(IzPathHost *grant) {
    IzPathHost observed;
    return grant ? observe_pair(grant, &observed) : EACCES;
}
