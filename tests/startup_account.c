#include "game_account.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static unsigned char bytes[40000];
static size_t used;
static bool read_failure;
static bool read_at(void *unused, uint64_t at, void *out, size_t count) {
    (void)unused;
    assert(count <= 48 + 64 * NUP_PACKAGE_LIMIT); // No full-index or full-NACP read for the picker.
    if (read_failure || !iz_span(at, count, used)) return false;
    memcpy(out, bytes + at, count);
    return true;
}
static void fixture(unsigned numbering, unsigned base_mode, unsigned update_mode) {
    memset(bytes, 0, sizeof bytes);
    const uint64_t data = 128 + 48 + 2 * 64;
    used = data;
    memcpy(bytes, "NUP\1", 4);
    iz_put64(bytes + 8, 128);
    iz_put64(bytes + 16, data - 128);
    iz_put64(bytes + 56, data);
    iz_put32(bytes + 72, 2);
    memcpy(bytes + 128, "TOC\1", 4);
    iz_put32(bytes + 132, 2);
    for (unsigned i = 0; i < 2; ++i) {
        unsigned char *p = bytes + 128 + 48 + i * 64;
        iz_put64(p, UINT64_C(0x0400000000010000) + (i ? 0x800 : 0));
        iz_put32(p + 20, i);
        p[24] = i;
        iz_put64(p + 32, used);
        iz_put32(p + 40, 8 + 0x4000);
        bytes[used] = 1 + numbering;
        iz_put32(bytes + used + 4, 0x4000);
        bytes[used + 8 + 0x3025] = i ? update_mode : base_mode;
        used += 8 + 0x4000;
    }
    iz_put64(bytes + 64, used);
}
int main(void) {
    for (unsigned numbering = 0; numbering < 2; ++numbering) {
        for (unsigned mode = 0; mode < 3; ++mode) {
            fixture(numbering, (mode + 1) % 3, mode);
            NupSource source = {read_at, NULL, NULL, used};
            assert(iz_nup_peek_startup_account(source) == (int)mode);
            // An absent or unknown update policy falls back to the base.
            bytes[used - 0x4000 + 0x3025] = 255;
            assert(iz_nup_peek_startup_account(source) == (int)((mode + 1) % 3));
            iz_put32(bytes + 128 + 48 + 64 + 40, 0);
            assert(iz_nup_peek_startup_account(source) == (int)((mode + 1) % 3));
            iz_put32(bytes + 128 + 48 + 40, 0);
            assert(iz_nup_peek_startup_account(source) == -1);
            source.size--;
            assert(iz_nup_peek_startup_account(source) == -1);
        }
    }
    fixture(0, 1, 0);
    read_failure = true;
    assert(iz_nup_peek_startup_account((NupSource){read_at, NULL, NULL, used}) == -1);
    assert(iz_nup_peek_startup_account((NupSource){0}) == -1);
    puts("Startup account: both metadata numberings, newest policy, base fallback, unknown/missing data and read failures passed.");
}
