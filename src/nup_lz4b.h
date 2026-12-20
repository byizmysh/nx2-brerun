#ifndef IZ_NUP_LZ4B_H
#define IZ_NUP_LZ4B_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { NUP_RAW, NUP_ZSTD, NUP_LZ4B };
enum { NUP_LZ4B_MAX_BLOCK = 64 * 1024, NUP_LZ4B_MIN_EXTENT = 33 };
typedef bool (*NupLz4bRead)(void *context, uint64_t offset, void *output, size_t bytes);
bool iz_lz4_decode(const void *encoded, size_t encoded_size, void *decoded, size_t size);

typedef struct {
    NupLz4bRead read;
    void *context;
    uint64_t offset, stored, size, table_end;
    uint32_t shift, blocks;
} NupLz4b;

bool nup_lz4b_open(NupLz4b *, NupLz4bRead, void *context,
                   uint64_t offset, uint64_t stored, uint64_t size);
/* Output and scratch must each hold a block, except for a short final output block. */
bool nup_lz4b_block(const NupLz4b *, uint32_t index, void *output, void *scratch, size_t *written);

/* One zero-initialized cursor per extent. Keep the table off the data path. */
enum { NUP_LZ4B_PAGE = 512 };
typedef struct {
    uint32_t next, available;
    unsigned char offsets[(NUP_LZ4B_PAGE + 1) * 8];
} NupLz4bCursor;
bool nup_lz4b_next(const NupLz4b *, NupLz4bCursor *, void *output, void *scratch, size_t *written);

#ifdef __cplusplus
}
#endif

#endif
