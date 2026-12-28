#include "nso.h"
#include "loader_memory.h"
#include "layered/patch_catalog.h"
#include "nup_lz4b.h"
#include "settings.h"
#include "zbic.h"

#include <stdlib.h>
#include <string.h>

enum { HEADER_SIZE = 256 };
#define MAPPING_LIMIT ((uint64_t)IZ_EXEFS_MAX_MIB << 20)

typedef struct {
    uint32_t source, offset, bytes, stored;
} Segment;

void iz_nso_close(Nx2Image *image) {
    if (image->image) free((unsigned char *)image->image - image->prefix);
    free((void *)image->svcs);
    memset(image, 0, sizeof(*image));
}

static bool describe(const unsigned char *h, const unsigned char *bytes, uint64_t image_size,
                     const Segment seg[3], Nx2Module *module) {
    const uint32_t mod0 = iz_le32(bytes + 4);
    if (!iz_span(mod0, 28, image_size) || memcmp(bytes + mod0, "MOD0", 4)) return false;
    const int64_t dynamic_at = (int64_t)mod0 + (int32_t)iz_le32(bytes + mod0 + 4);
    const uint64_t bss_end = (uint64_t)mod0 + iz_le32(bytes + mod0 + 12);
    const int64_t object = (int64_t)mod0 + (int32_t)iz_le32(bytes + mod0 + 24);
    uint64_t end = image_size + iz_le32(h + 60);
    if (bss_end > end) end = bss_end;
    end = iz_nso_round_pages(end);
    if (dynamic_at < 0 || object < 0 ||
        (uint64_t)object >= end || !iz_span((uint64_t)dynamic_at, 16, image_size)) return false;

    uint64_t sym = (uint64_t)seg[1].offset + iz_le32(h + 152);
    uint64_t strs = (uint64_t)seg[1].offset + iz_le32(h + 144);
    uint64_t count = iz_le32(h + 156) / 24, strings = iz_le32(h + 148);
    if (!count) {
        uint64_t hash = 0;
        bool terminated = false;
        for (uint64_t at = (uint64_t)dynamic_at; iz_span(at, 16, image_size); at += 16) {
            const uint64_t tag = iz_le64(bytes + at), val = iz_le64(bytes + at + 8);
            if (!tag) { terminated = true; break; }
            if (tag == 4) hash = val;
            else if (tag == 5) strs = val;
            else if (tag == 6) sym = val;
            else if (tag == 10) strings = val;
        }
        if (!terminated) return false;
        if (hash) {
            if (!iz_span(hash, 8, image_size)) return false;
            count = iz_le32(bytes + hash + 4);
        } else if (strs > sym) count = (strs - sym) / 24;
    }
    if (count > 1000000 || !iz_span(sym, count * 24, image_size) ||
        !iz_span(strs, strings, image_size)) return false;

    module->data_off = seg[2].offset;
    module->end = end;
    module->mod0 = mod0;
    module->dynamic = (uint64_t)dynamic_at;
    module->dynsym = sym;
    module->nsyms = count;
    module->dynstr = strs;
    module->dynstr_size = strings;
    module->module_object = (uint64_t)object;
    return true;
}

static bool uses_dynamic_modules(const Nx2Module *m, const unsigned char *data) {
    static const char symbol[] = "_ZN2nn2ro10LoadModule";
    for (uint64_t i = 0; i < m->nsyms; ++i) {
        const unsigned char *entry = data + m->dynsym + i * 24;
        const uint32_t name = iz_le32(entry);
        if (!iz_le64(entry + 8) && iz_span(name, sizeof(symbol) - 1, m->dynstr_size) &&
            !memcmp(data + m->dynstr + name, symbol, sizeof(symbol) - 1)) return true;
    }
    return false;
}

// Only the larger modules need this extra planning. Initially the source
// size is known. After validating the header use the decoded segments, BSS
// and temporary copy needed when expanding the mapping's first page.
static bool fits_workspace(const IzModuleRoom *room, uint64_t source, uint64_t end,
                           uint64_t bss, IzExefsFailure *failure) {
    if (!room) return true;
    // The staging overhead covers one small temporary copy. If many small
    // modules have filled the mapped budget, stop before allocating another.
    const uint64_t small = (uint64_t)IZ_EXEFS_MIN_MIB << 20;
    if (source <= small && end <= small) {
        const uint64_t need = room->previous + iz_nso_round_pages(end ? end : source);
        // A new build can contain a larger module than the measured run.
        // Charge the borrowed step back before allocating either copy.
        const uint64_t step = (uint64_t)IZ_ROOM_STEP << 20;
        const bool large_copy = source > small - step || end > small - step;
        const uint64_t extra = room->fitted && large_copy ? step : 0;
        if (need + extra <= room->available) return true;
        if (failure) *failure = (IzExefsFailure){IZ_EXEFS_CHECK_TOTAL, need + extra, room->available};
        return false;
    }
    const uint64_t copy = iz_nso_round_pages(end ? end : source);
    const uint64_t second = source > copy ? source : copy;
    const uint64_t live = second > bss ? second : bss;
    const uint64_t need = room->previous + copy + live + (1u << 20) + IZ_NSO_PAGE;
    if (room->peak && need > *room->peak) *room->peak = need;
    if (need <= room->available) return true;
    if (failure) *failure = (IzExefsFailure){IZ_EXEFS_CHECK_WORKSPACE, need, room->available};
    return false;
}

bool iz_nso_prepare(const Nup *nup, const NupFile *file, const char *name, uint64_t budget,
                    uint64_t initialized_limit, Nx2Module *module, Nx2Image *image, const char **error,
                    IzExefsFailure *failure) {
    return iz_nso_prepare_sized(nup, file, name, budget, initialized_limit, module, image, error, failure, NULL);
}

bool iz_nso_prepare_sized(const Nup *nup, const NupFile *file, const char *name, uint64_t budget,
                          uint64_t initialized_limit, Nx2Module *module, Nx2Image *image, const char **error,
                          IzExefsFailure *failure, const IzModuleRoom *room) {
    const char *reason = "Invalid ExeFS module size.";
    unsigned char *source = NULL, *mapping = NULL;
    uint32_t *svcs = NULL;
    if (failure) *failure = (IzExefsFailure){0};
    if (file->size < HEADER_SIZE || file->size > MAPPING_LIMIT || file->stored > MAPPING_LIMIT) goto fail;
    reason = IZ_EXEFS_BUDGET_ERROR;
    const uint64_t file_bytes = file->size > file->stored ? file->size : file->stored;
    if (file_bytes > initialized_limit) {
        if (failure) *failure = (IzExefsFailure){IZ_EXEFS_CHECK_FILE, file_bytes, initialized_limit};
        goto fail;
    }
    if (room && (room->fitted || file->size > room->available || room->previous > room->available - file->size) &&
        !fits_workspace(room, file->size, 0, 0, failure)) goto fail;
    reason = "Not enough memory to read an ExeFS module.";
    source = malloc((size_t)file->size);
    if (!source) goto fail;
    reason = "Could not read or verify an ExeFS module.";
    if (!nup_read_file(nup, file, source, (size_t)file->size)) goto fail;

    reason = "Unsupported ExeFS module format.";
    if (memcmp(source, "NSO0", 4)) goto fail;
    const uint32_t flags = iz_le32(source + 12);
    if (flags & ~0xffu) goto fail;
    Segment seg[3];
    uint64_t end = 0;
    for (unsigned k = 0; k < 3; ++k) {
        const unsigned char *h = source + 16 + k * 16;
        seg[k] = (Segment){iz_le32(h), iz_le32(h + 4), iz_le32(h + 8), iz_le32(source + 96 + k * 4)};
        if (seg[k].offset < end || (seg[k].offset & (IZ_NSO_PAGE - 1)) ||
            !iz_span(seg[k].offset, seg[k].bytes, MAPPING_LIMIT) ||
            !iz_span(seg[k].source, seg[k].stored, file->size)) goto fail;
        end = (uint64_t)seg[k].offset + seg[k].bytes;
    }
    if (seg[0].offset || seg[0].bytes < 12 || (seg[0].bytes & 3)) goto fail;
    reason = IZ_EXEFS_BUDGET_ERROR;
    if (end > initialized_limit) {
        if (failure) *failure = (IzExefsFailure){IZ_EXEFS_CHECK_SEGMENTS, end, initialized_limit};
        goto fail;
    }
    if (!fits_workspace(room, file->size, end, iz_le32(source + 60), failure)) goto fail;
    const uint64_t staging = iz_nso_round_pages(end) + 2 * IZ_NSO_PAGE;
    if (staging > budget) {
        if (failure) *failure = (IzExefsFailure){IZ_EXEFS_CHECK_MAPPING, staging, budget};
        goto fail;
    }
    reason = "Not enough memory for an ExeFS module.";
    /* Decode into the pages the loader will map. The first page holds the NRO header and thunks. */
    mapping = aligned_alloc(IZ_NSO_PAGE, (size_t)iz_nso_round_pages(end) + IZ_NSO_PAGE);
    if (!mapping) goto fail;
    br_loader_sample(); // Both the input and decoded module are live.
    unsigned char *bytes = mapping + IZ_NSO_PAGE;
    memset(bytes, 0, (size_t)end);

    reason = "A segment of an ExeFS module is damaged.";
    for (unsigned k = 0; k < 3; ++k) {
        const Segment s = seg[k];
        if (!(flags & (1u << k))) {
            if (s.stored < s.bytes) goto fail;
            memcpy(bytes + s.offset, source + s.source, s.bytes);
        } else if ((flags & 0x80) && s.stored >= 4 && !memcmp(source + s.source, "ZBIC", 4)) {
            if (!iz_zbic_decode(source + s.source, s.stored, bytes + s.offset, s.bytes)) {
                reason = "A ZBIC segment of an ExeFS module could not be decoded.";
                goto fail;
            }
        } else if (!iz_lz4_decode(source + s.source, s.stored, bytes + s.offset, s.bytes)) goto fail;
        if ((flags & (8u << k)) && nup->source.hash &&
            !nup->source.hash(bytes + s.offset, s.bytes, source + 160 + k * 32)) goto fail;
    }
#ifdef __SWITCH__
    const int applied = iz_direct_patch_module(iz_dir, source + 0x40, bytes, end);
    if (applied < 0) {
        reason = "Direct patches conflict or changed. Review Mods > Code patches.";
        goto fail;
    }
    if (applied) nx2_log("[mods] %s: %u Direct patches applied\n", name, (uint64_t)applied);
#endif
    if (!strcmp(name, "main") && iz_le32(bytes) != 1) {
        reason = "This is not a native Switch 2 program.";
        goto fail;
    }
    reason = "Invalid dynamic tables in an ExeFS module.";
    *module = (Nx2Module){.name = name};
    if (!describe(source, bytes, end, seg, module)) goto fail;
    if (uses_dynamic_modules(module, bytes)) {
        reason = "This title uses dynamic modules. This build supports whole modules only.";
        goto fail;
    }
    free(source);
    source = NULL;
    size_t count = 0;
    for (size_t at = 0; at < seg[0].bytes; at += 4)
        if ((iz_le32(bytes + at) & 0xffe0001fu) == 0xd4000001u) ++count;
    reason = "The module exceeds the current whole-image layout limit.";
    const uint64_t prefix = iz_nso_prefix_bytes((uint32_t)count);
    if (!prefix) goto fail;
    const uint64_t footprint = module->end + prefix + IZ_NSO_PAGE;
    reason = IZ_EXEFS_BUDGET_ERROR;
    if (footprint > budget) {
        if (failure) *failure = (IzExefsFailure){IZ_EXEFS_CHECK_MAPPING, footprint, budget};
        goto fail;
    }
    reason = "Not enough memory for the module's system-call table.";
    if (count && !(svcs = malloc(count * 2 * sizeof(*svcs)))) goto fail;
    if (prefix > IZ_NSO_PAGE) {
        reason = "Not enough memory to extend the module's system-call table.";
        unsigned char *larger = aligned_alloc(IZ_NSO_PAGE, (size_t)(prefix + iz_nso_round_pages(end)));
        if (!larger) goto fail;
        br_loader_sample(); // Include both buffers before releasing the old one.
        memcpy(larger + prefix, bytes, (size_t)end);
        free(mapping);
        mapping = larger;
        bytes = larger + prefix;
    }
    size_t i = 0;
    for (size_t at = 0; at < seg[0].bytes; at += 4) {
        const uint32_t instruction = iz_le32(bytes + at);
        if ((instruction & 0xffe0001fu) != 0xd4000001u) continue;
        svcs[i++] = (uint32_t)at;
        svcs[i++] = (instruction >> 5) & 0xffffu;
    }
    *image = (Nx2Image){.image = bytes, .image_size = end, .text_size = seg[0].bytes,
        .ro_off = seg[1].offset, .ro_size = seg[1].bytes, .svcs = svcs, .nsvcs = (uint32_t)count, .prefix = prefix};
    free(source);
    return true;

fail:
    free(svcs);
    free(mapping);
    free(source);
    if (error) *error = reason;
    return false;
}
