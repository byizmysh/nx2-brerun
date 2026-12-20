#ifndef IZ_SD_PARTS_H
#define IZ_SD_PARTS_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* A pending sibling is deliberately left intact after cancellation or a crash.
 * It is never treated as a finished archive and is never removed automatically. */
typedef enum {
    IZ_SD_PARTS_OK, IZ_SD_PARTS_INVALID, IZ_SD_PARTS_EXISTS,
    IZ_SD_PARTS_NO_SPACE, IZ_SD_PARTS_INTERRUPTED, IZ_SD_PARTS_CHANGED,
    IZ_SD_PARTS_IO_ERROR, IZ_SD_PARTS_LARGE_CONFIRM
} IzSdPartsStatus;

/* Total work covers copy, source readback and destination readback. */
typedef bool (*IzSdPartsProgress)(void *user, uint64_t copied, uint64_t total);

typedef struct {
    IzSdPartsStatus status;
    uint64_t bytes, free_bytes;
    unsigned parts;
    bool free_known;
    char pending[512];
    unsigned char sha256[32];
} IzSdPartsResult;

/* The output directory must not exist. The original source is retained. */
void iz_sd_parts_split(const char *source, const char *output_directory, uint64_t part_size,
                       IzSdPartsProgress progress, void *user, IzSdPartsResult *result);

/* The output file must not exist. All numbered parts remain in place.
 * A result larger than FAT32's single-file limit needs an explicit second
 * call through _ex. The mounted SD format is not exposed by libnx. */
void iz_sd_parts_join(const char *first_part, const char *output_file,
                      IzSdPartsProgress progress, void *user, IzSdPartsResult *result);
void iz_sd_parts_join_ex(const char *first_part, const char *output_file, bool allow_large,
                         IzSdPartsProgress progress, void *user, IzSdPartsResult *result);

#ifdef __cplusplus
}
#endif
#endif
