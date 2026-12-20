// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "nup.h"
#include <zstd.h>

#include "nup_limits.h"
#define BR_FRAME_ERROR "Cannot read a compressed file header. Check the NUP and its parts."

// The streaming reader shares one static workspace across the game and DLC.
// Avoid an extra seek per asset. Only large files normally need a wider window.
// A concatenated stream can have different frame sizes. Reserve for the largest
// possible remaining frame in that case, within the same absolute limit.
static inline const char *br_nup_window(const NupSource *source, const NupFile *file, size_t *window) {
    if (*window < BR_WINDOW_DEFAULT) *window = BR_WINDOW_DEFAULT;
    if (file->size <= BR_WINDOW_DEFAULT) return NULL;
    unsigned char head[ZSTD_FRAMEHEADERSIZE_MAX];
    const size_t size = file->stored < sizeof head ? (size_t)file->stored : sizeof head;
    ZSTD_frameHeader info;
    if (!size || !source->read(source->user, file->offset, head, size) ||
        ZSTD_getFrameHeader(&info, head, size) != 0) return BR_FRAME_ERROR;
    if (info.dictID) return "This NUP needs an external Zstandard dictionary.";
    if (info.windowSize > BR_WINDOW_LIMIT) return BR_WINDOW_ERROR;
    if (info.frameContentSize != ZSTD_CONTENTSIZE_UNKNOWN && info.frameContentSize > file->size)
        return "A compressed file exceeds its size in the NUP index.";
    size_t need = (size_t)info.windowSize;
    if (info.frameContentSize != file->size)
        need = file->size < BR_WINDOW_LIMIT ? (size_t)file->size : BR_WINDOW_LIMIT;
    if (need > *window) *window = need;
    return NULL;
}
