#include "nup_lz4b.h"

#include "nup.h"

#include <string.h>

static bool lz4_length(const unsigned char **it, const unsigned char *end, size_t *length) {
    if (*length != 15) return true;
    unsigned char extra;
    do {
        if (*it == end) return false;
        extra = *(*it)++;
        *length += extra;
    } while (extra == 255);
    return true;
}

bool iz_lz4_decode(const void *encoded, size_t encoded_size, void *decoded, size_t size) {
    const unsigned char *it = encoded, *end = it + encoded_size;
    unsigned char *out = decoded;
    size_t at = 0;
    while (it < end) {
        const unsigned char token = *it++;
        size_t literal = token >> 4;
        if (!lz4_length(&it, end, &literal) || literal > (size_t)(end - it) || literal > size - at)
            return false;
        memcpy(out + at, it, literal);
        at += literal;
        it += literal;
        if (it == end) return at == size;
        if (end - it < 2) return false;
        const size_t distance = (unsigned)it[0] | (unsigned)it[1] << 8;
        it += 2;
        size_t match = token & 15;
        if (!distance || distance > at || !lz4_length(&it, end, &match) || match + 4 > size - at)
            return false;
        match += 4;
        for (size_t i = 0; i < match; ++i, ++at) out[at] = out[at - distance];
    }
    return at == size;
}

/* Extent format from hellmew's upstream codec 2 specification. */
bool nup_lz4b_open(NupLz4b *extent, NupLz4bRead read, void *context,
                   uint64_t offset, uint64_t stored, uint64_t size) {
    unsigned char header[16], boundary[8];
    if (!size || stored < NUP_LZ4B_MIN_EXTENT || offset > UINT64_MAX - stored ||
        !read(context, offset, header, sizeof header) || memcmp(header, "LZ4B", 4) || iz_le32(header + 12))
        return false;
    const uint32_t shift = iz_le32(header + 4), blocks = iz_le32(header + 8);
    if (shift < 12 || shift > 16 || ((size - 1) >> shift) + 1 != blocks) return false;
    const uint64_t last = 16 + (uint64_t)blocks * 8, table_end = last + 8;
    if (table_end >= stored ||
        !read(context, offset + 16, boundary, sizeof boundary) || iz_le64(boundary) != table_end ||
        !read(context, offset + last, boundary, sizeof boundary) || iz_le64(boundary) != stored)
        return false;
    *extent = (NupLz4b){read, context, offset, stored, size, table_end, shift, blocks};
    return true;
}

static bool decode_block(const NupLz4b *extent, uint32_t index, const unsigned char offsets[16],
                         void *output, void *scratch, size_t *written) {
    const uint64_t start = iz_le64(offsets), end = iz_le64(offsets + 8);
    const uint64_t remaining = extent->size - ((uint64_t)index << extent->shift);
    const size_t full = (size_t)1 << extent->shift;
    const size_t plain = remaining < full ? (size_t)remaining : full;
    if (start < extent->table_end || end <= start || end > extent->stored || end - start > plain) return false;
    const size_t packed = (size_t)(end - start);
    if (packed == plain) {
        if (!extent->read(extent->context, extent->offset + start, output, plain)) return false;
    } else if (!extent->read(extent->context, extent->offset + start, scratch, packed) ||
               !iz_lz4_decode(scratch, packed, output, plain)) return false;
    *written = plain;
    return true;
}

bool nup_lz4b_block(const NupLz4b *extent, uint32_t index, void *output, void *scratch, size_t *written) {
    unsigned char offsets[16];
    if (index >= extent->blocks ||
        !extent->read(extent->context, extent->offset + 16 + (uint64_t)index * 8, offsets, sizeof offsets))
        return false;
    return decode_block(extent, index, offsets, output, scratch, written);
}

bool nup_lz4b_next(const NupLz4b *extent, NupLz4bCursor *cursor, void *output, void *scratch, size_t *written) {
    const uint32_t index = cursor->next;
    if (index >= extent->blocks) return false;
    const unsigned slot = index % NUP_LZ4B_PAGE;
    if (!slot) {
        const uint32_t remaining = extent->blocks - index;
        const unsigned n = remaining < NUP_LZ4B_PAGE ? remaining : NUP_LZ4B_PAGE;
        const uint64_t previous = index ? iz_le64(cursor->offsets + NUP_LZ4B_PAGE * 8) : extent->table_end;
        cursor->available = 0;
        if (!extent->read(extent->context, extent->offset + 16 + (uint64_t)index * 8,
                          cursor->offsets, (n + 1) * 8) ||
            iz_le64(cursor->offsets) != previous ||
            (n == remaining && iz_le64(cursor->offsets + n * 8) != extent->stored)) return false;
        cursor->available = n;
    }
    if (slot >= cursor->available ||
        !decode_block(extent, index, cursor->offsets + slot * 8, output, scratch, written)) return false;
    cursor->next++;
    return true;
}
