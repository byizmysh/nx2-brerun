#include "nso.h"
#include "settings.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void *__real_malloc(size_t);
void *__real_aligned_alloc(size_t, size_t);
void __real_free(void *);
static unsigned allocation, fail_at, live;
static void *owned[16];
static void *record(void *p) {
    if (p) { assert(live < 16); owned[live++] = p; }
    return p;
}
void *__wrap_malloc(size_t n) {
    if (++allocation == fail_at) return NULL;
    return record(__real_malloc(n));
}
void *__wrap_aligned_alloc(size_t a, size_t n) {
    assert(!(n % a));
    if (++allocation == fail_at) return NULL;
    return record(__real_aligned_alloc(a, n));
}
void __wrap_free(void *p) {
    if (p) {
        unsigned i = 0;
        while (i < live && owned[i] != p) ++i;
        assert(i < live);
        owned[i] = owned[--live];
    }
    __real_free(p);
}
static bool io_error;
static bool read_at(void *context, uint64_t off, void *out, size_t size) {
    if (io_error) return false;
    memcpy(out, (const unsigned char *)context + off, size);
    return true;
}
static unsigned char *fixture(unsigned calls, Nup *nup, NupFile *file) {
    const uint32_t text = 12 + calls * 4;
    const uint32_t ro = (uint32_t)iz_nso_round_pages(text), data = ro + 4096, end = data + 4096;
    unsigned char *p = calloc(1, 256 + end);
    assert(p);
    memcpy(p, "NSO0", 4);
    const uint32_t offsets[] = {0, ro, data}, sizes[] = {text, 4096, 4096};
    for (unsigned i = 0; i < 3; ++i) {
        iz_put32(p + 16 + i * 16, 256 + offsets[i]);
        iz_put32(p + 20 + i * 16, offsets[i]);
        iz_put32(p + 24 + i * 16, sizes[i]);
        iz_put32(p + 96 + i * 4, sizes[i]);
    }
    iz_put32(p + 144, 24); // dynstr, one empty name
    iz_put32(p + 148, 1);
    iz_put32(p + 152, 0); // dynsym, one null symbol
    iz_put32(p + 156, 24);
    iz_put32(p + 256, 1); // Native module marker
    iz_put32(p + 260, data);
    for (unsigned i = 0; i < calls; ++i) iz_put32(p + 268 + i * 4, 0xd4000001u | ((i % 128) << 5));
    memcpy(p + 256 + data, "MOD0", 4);
    iz_put32(p + 260 + data, 32); // terminating dynamic table
    iz_put32(p + 280 + data, 64); // module object
    *nup = (Nup){.source = {read_at, NULL, p, 256 + end}};
    *file = (NupFile){.size = 256 + end, .stored = 256 + end};
    return p;
}
static void run(unsigned calls, unsigned failure, uint64_t budget, bool success) {
    Nup nup; NupFile file;
    unsigned char *input = fixture(calls, &nup, &file);
    Nx2Module module = {0}; Nx2Image image = {0}; IzExefsFailure detail = {0};
    const char *reason = NULL;
    allocation = 0; fail_at = failure;
    assert(!live);
    const bool ready = iz_nso_prepare(&nup, &file, "main", budget, 64u << 20,
                                      &module, &image, &reason, &detail);
    assert(ready == success);
    if (ready) {
        assert(image.nsvcs == calls && image.prefix == iz_nso_prefix_bytes(calls));
        assert(!((uintptr_t)(image.image - image.prefix) & 4095));
        assert(!memcmp(image.image, input + 256, (size_t)image.image_size));
        assert(iz_nso_mapping_bytes(&module, &image) <= budget);
        for (unsigned i = 0; i < calls; ++i) {
            assert(image.svcs[2 * i] == 12 + i * 4);
            assert(image.svcs[2 * i + 1] == i % 128);
        }
        iz_nso_close(&image);
        assert(!image.image && !image.svcs && !image.prefix);
        iz_nso_close(&image);
    } else {
        assert(reason && *reason && !image.image && !image.svcs);
        if (failure >= 3) assert(strstr(reason, "system-call table"));
    }
    assert(!live);
    __real_free(input);
}
static void large_bss(uint32_t offset, uint64_t budget, bool success) {
    Nup nup;
    NupFile file;
    unsigned char *input = fixture(0, &nup, &file);
    const uint32_t mod0 = iz_le32(input + 260);
    iz_put32(input + 256 + mod0 + 12, offset);
    Nx2Module module = {0};
    Nx2Image image = {0};
    IzExefsFailure detail = {0};
    const char *reason = NULL;
    allocation = fail_at = 0;
    assert(iz_nso_prepare(&nup, &file, "main", budget, 64u << 20, &module, &image, &reason, &detail) == success);
    const uint64_t expected = iz_nso_round_pages((uint64_t)mod0 + offset) + 2 * IZ_NSO_PAGE;
    if (success) {
        assert(image.image_size < 64u << 20);
        assert(iz_nso_mapping_bytes(&module, &image) == expected);
        iz_nso_close(&image);
    } else {
        assert(detail.check == IZ_EXEFS_CHECK_MAPPING && detail.required == expected && detail.available == budget);
    }
    assert(allocation == 2 && !live);
    __real_free(input);
}

static void auto_room(void) {
    Nup nup;
    NupFile file;
    unsigned char *in = fixture(0, &nup, &file);
    Nx2Module module = {0};
    Nx2Image image = {0};
    IzExefsFailure detail = {0};
    const char *why = NULL;
    const uint64_t limit = (uint64_t)IZ_EXEFS_AUTO_MAX_MIB << 20;
    uint64_t peak = 0;
    IzModuleRoom room = {.available = 216u << 20, .peak=&peak};
    room.previous=room.available;
    assert(!iz_nso_prepare_sized(&nup,&file,"sdk",room.available,limit,&module,&image,&why,&detail,&room));
    assert(!live && detail.check==IZ_EXEFS_CHECK_TOTAL && detail.required>room.available);
    // If a module grows after a measured run, put the 8 MiB credit back
    // before allocating the input buffer, even on a previously valid hint.
    IzModuleRoom lean = {.previous=12u<<20,.available=104u<<20,.fitted=true};
    NupFile changed=file;
    changed.size=changed.stored=89u<<20;
    allocation=0;
    assert(!iz_nso_prepare_sized(&nup,&changed,"sdk",limit,limit,&module,&image,&why,&detail,&lean));
    assert(!allocation && !live && detail.required==(109ull<<20));
    assert(iz_nso_prepare_sized(&nup,&file,"sdk",limit,limit,&module,&image,&why,&detail,&lean));
    iz_nso_close(&image);
    assert(!live);
    room.previous=0;
    // A small synthetic file with a large, page-aligned final segment.
    // The test checks decoded size without a large archive on disk.
    allocation = fail_at = 0;
    const unsigned data = 97u << 20;
    iz_put32(in + 48 + 4, data);
    iz_put32(in + 260, data);
    assert(iz_nso_prepare_sized(&nup, &file, "main", room.available, limit, &module, &image, &why, &detail, &room));
    assert(image.image_size > (96u << 20) && peak>image.image_size && peak<=room.available);
    iz_nso_close(&image);
    assert(!live);
    assert(!iz_nso_prepare_sized(&nup, &file, "main", room.available, 96u << 20, &module, &image, &why, &detail, NULL));
    assert(!live && detail.check == IZ_EXEFS_CHECK_SEGMENTS);
    room.previous = 100u << 20;
    assert(!iz_nso_prepare_sized(&nup, &file, "main", room.available, limit, &module, &image, &why, &detail, &room));
    assert(!live && detail.check == IZ_EXEFS_CHECK_WORKSPACE && detail.required > room.available);
    assert(peak==detail.required);
    room.available = detail.required;
    assert(iz_nso_prepare_sized(&nup, &file, "main", room.available, limit, &module, &image, &why, &detail, &room));
    iz_nso_close(&image);
    allocation = 0;
    file.size = file.stored = limit;
    assert(!iz_nso_prepare_sized(&nup, &file, "main", room.available, limit, &module, &image, &why, &detail, &room));
    assert(detail.check == IZ_EXEFS_CHECK_WORKSPACE && !allocation && !live);
    ++file.size;
    assert(!iz_nso_prepare_sized(&nup, &file, "main", room.available, limit, &module, &image, &why, &detail, &room));
    assert(detail.check == IZ_EXEFS_CHECK_FILE && !allocation && !live);
    __real_free(in);
    puts("PASS 97 MiB module in Auto, manual cap, cumulative reserve, retry, upper bound and cleanup");
}

int main(void) {
    auto_room();
    const unsigned counts[] = {0, 1, 165, 166, 1000, 43684};
    for (unsigned i = 0; i < sizeof counts / sizeof *counts; ++i) run(counts[i], 0, 64u << 20, true);
    assert(iz_nso_prefix_bytes(165) == 4096 && iz_nso_prefix_bytes(166) == 8192);
    assert(!iz_nso_prefix_bytes(43685) && !iz_nso_prefix_bytes(UINT32_MAX));
    run(43685, 0, 64u << 20, false);
    // 166 calls: three image pages + two prefix pages + the argument page.
    run(166, 0, 6 * 4096, true);
    run(166, 0, 6 * 4096 - 1, false);
    for (unsigned failure = 1; failure <= 4; ++failure) run(166, failure, 64u << 20, false);
    io_error = true;
    run(166, 0, 64u << 20, false);
    io_error = false;
    run(166, 0, 64u << 20, true);
    const uint64_t max_budget = (uint64_t)IZ_EXEFS_MAX_MIB << 20;
    large_bss(UINT32_C(0x80000000), max_budget, true);
    large_bss(UINT32_C(0x80000000), 1880ull << 20, false);
    large_bss(UINT32_MAX, max_budget, false);
    puts("NSO prefix: small/large modules, page boundary, bounded prefix, exact budget, every allocation failure, I/O failure and cleanup passed.");
}
