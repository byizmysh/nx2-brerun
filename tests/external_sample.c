// SPDX-License-Identifier: GPL-2.0-or-later
#include "external_source.h"
#include <assert.h>
#include <errno.h>
#include <openssl/evp.h>
#include <stdio.h>
#include <string.h>

static uint64_t size, changed = UINT64_MAX;
static unsigned bytes_read, calls, fail_at;
static int failure;
static bool split, pc;
static uint64_t sizes[3];

static int list(void *ctx, const char *path, IzExternalVisit visit, void *u) {
    (void)ctx;
    assert(split && !pc && !strcmp(path, "/game/romfs.bin"));
    return visit("02", false, sizes[2], u) && visit("00", false, sizes[0], u) && visit("01", false, sizes[1], u)
               ? 0
               : ECANCELED;
}
static uint8_t at(uint64_t n) { return (uint8_t)(n ^ (n >> 17) ^ (n >> 30) ^ (n >> 49)); }
static int read_bytes(void *ctx, const char *path, uint64_t expected, uint64_t off, void *buf, size_t count) {
    (void)ctx;
    uint64_t base = 0;
    if (split && !pc) {
        const char *names[] = {"/game/romfs.bin/00", "/game/romfs.bin/01", "/game/romfs.bin/02"};
        unsigned index = 0;
        for (; index < 3 && strcmp(path, names[index]); ++index)
            base += sizes[index];
        assert(index < 3 && sizes[index] == expected);
    } else
        assert(!strcmp(path, "/game/romfs.bin") && expected == size);
    assert(off < expected && count && count <= expected - off && count <= 4096);
    if (++calls == fail_at) return failure;
    bytes_read += count;
    for (size_t i = 0; i < count; ++i) {
        uint64_t position = base + off + i;
        ((uint8_t *)buf)[i] = at(position) ^ (position == changed);
    }
    return 0;
}
static int sample(uint8_t digest[32]) {
    const IzExternalSource src = {.list = list, .read = read_bytes};
    const IzExternalGame game = {.folder = "/game", .parts = split ? 3 : 0, .image_bytes = size};
    bytes_read = calls = 0;
    int rc = iz_external_sample(&src, &game, pc, digest);
    assert(bytes_read <= 16384);
    return rc;
}
static void expected(uint8_t hash[32]) {
    uint8_t samples[16384];
    size_t index = 0;
    for (unsigned i = 0; i < 4; i++) {
        uint64_t offset = i * 4096u;
        if (size > sizeof samples) offset = (uint64_t)(((__uint128_t)(size - 4096) * i) / 3);
        if (offset >= size) break;
        size_t count = size - offset < 4096 ? (size_t)(size - offset) : 4096;
        for (size_t j = 0; j < count; ++j)
            samples[index++] = at(offset + j);
    }
    unsigned n = 0;
    assert(EVP_Digest(samples, index, hash, &n, EVP_sha256(), NULL) == 1 && n == 32 && index == bytes_read);
}
int main(void) {
    uint8_t a[32], b[32];
    const uint64_t cases[] = {1, 4095, 4096, 4097, 16383, 16384, 16385, 6981913, INT64_MAX};
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        size = cases[i];
        split = pc = false;
        assert(!sample(a));
        expected(b);
        assert(!memcmp(a, b, 32));
    }
    size = 220000;
    split = false;
    assert(!sample(a));
    assert(bytes_read == 16384 && calls == 4);
    // Both the first and second sample cross physical part boundaries.
    sizes[0] = 23;
    sizes[1] = 72020;
    sizes[2] = size - sizes[0] - sizes[1];
    split = true;
    assert(!sample(b) && !memcmp(a, b, 32) && calls == 6);
    pc = true;
    assert(!sample(b) && !memcmp(a, b, 32) && calls == 4);
    pc = false;
    changed = size - 7;
    assert(!sample(b) && memcmp(a, b, 32));
    changed = 10000;
    assert(!sample(b) && !memcmp(a, b, 32)); // Outside the sample.
    changed = UINT64_MAX;
    fail_at = 2;
    failure = ECANCELED;
    assert(sample(b) == ECANCELED);
    failure = ECONNRESET;
    assert(sample(b) == ECONNRESET);
    fail_at = 0;
    sizes[2]++;
    assert(sample(b) == ESTALE && !calls);
    puts("RomFS range fingerprints: whole, multipart USB, combined PC, limits, sampled and unsampled changes, "
         "cancellation and disconnect passed.");
}
