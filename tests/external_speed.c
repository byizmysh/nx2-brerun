// SPDX-License-Identifier: GPL-2.0-or-later
#include "external_source.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

enum { CHUNK = 262144 };
static uint64_t sizes[2], total, read_so_far, ns, step;
static unsigned requests, fail_at;
static bool pc, split, hole, clock_fails;
int __wrap_clock_gettime(clockid_t clock, struct timespec *now) {
    assert(clock == CLOCK_MONOTONIC);
    ns += step;
    if (clock_fails) return -1;
    now->tv_sec = ns / 1000000000;
    now->tv_nsec = ns % 1000000000;
    return 0;
}
static int list(void *ctx, const char *path, IzExternalVisit visit, void *u) {
    (void)ctx;
    assert(split && !pc && !strcmp(path, "/G/romfs.bin"));
    if (!visit(hole ? "02" : "01", false, sizes[1], u) || !visit("00", false, sizes[0], u)) return ECANCELED;
    return 0;
}
static int read_file(void *ctx, const char *path, uint64_t expected, uint64_t off, void *out, size_t bytes) {
    (void)ctx;
    assert(out && bytes && bytes <= CHUNK);
    if (!pc && split) {
        unsigned part = read_so_far >= sizes[0];
        assert(!strcmp(path, part ? "/G/romfs.bin/01" : "/G/romfs.bin/00"));
        assert(expected == sizes[part] && off == read_so_far - (part ? sizes[0] : 0));
    } else
        assert(!strcmp(path, "/G/romfs.bin") && expected == total && off == read_so_far);
    assert(bytes <= expected - off);
    if (++requests == fail_at) return ECANCELED;
    read_so_far += bytes;
    return 0;
}
static int sample(IzExternalSpeed *speed) {
    read_so_far = 0;
    requests = 0;
    ns = 1000000000;
    IzExternalSource src = {.read = read_file, .list = list};
    IzExternalGame game = {.folder = "/G", .parts = split ? 2 : 0, .image_bytes = total};
    return iz_external_measure(&src, &game, pc, speed);
}
int main(void) {
    IzExternalSpeed speed = {0};
    step = 10000000;
    total = 24 * 1024 * 1024;
    assert(!sample(&speed) && speed.measured && speed.bytes == 8 * 1024 * 1024 && requests == 32);
    assert(speed.elapsed_ns == 32 * step && speed.mib_per_sec == 25.0);
    split = true;
    sizes[0] = CHUNK + 37;
    sizes[1] = 500731;
    total = sizes[0] + sizes[1];
    assert(!sample(&speed) && speed.bytes == total && requests == 4);
    pc = true;
    assert(!sample(&speed) && speed.bytes == total && requests == 3);
    pc = false;
    total++;
    assert(sample(&speed) == ESTALE && !speed.measured && !requests);
    total--;
    hole = true;
    assert(sample(&speed) == EBADMSG && !requests);
    hole = false;
    fail_at = 2;
    assert(sample(&speed) == ECANCELED && !speed.measured && !speed.bytes);
    fail_at = 0;
    split = false;
    total = 1;
    assert(!sample(&speed) && speed.bytes == 1 && requests == 1);
    total = 16 * 1024 * 1024;
    step = 1100000000;
    assert(!sample(&speed) && speed.bytes == 2 * CHUNK && requests == 2);
    clock_fails = true;
    assert(!sample(&speed) && !speed.measured && !speed.bytes);
    puts("Timed bounded sequential reads, split USB ranges, combined PC image, cancellation and unavailable clock "
         "passed.");
}
