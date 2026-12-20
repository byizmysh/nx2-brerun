// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "../external_source.h"
#include "../switch_archive_internal.h"

// Inspection and gameplay use the same path. The borrowed archive belongs
// to this stack frame only. No stream or network ownership crosses handoff.
typedef struct {
    IzExternalSource *src;
    const char *path;
    uint64_t size;
    bool (*cancel)(void *);
    void *owner;
    bool failed;
} BrImage;

static bool br_image_read(void *ctx, unsigned part, uint64_t pos, void *dst, size_t bytes) {
    BrImage *im = ctx;
    if (im->failed || part || pos > im->size || bytes > im->size - pos || im->cancel(im->owner) ||
        im->src->read(im->src->ctx, im->path, im->size, pos, dst, bytes)) {
        im->failed = true;
        return false;
    }
    return true;
}

static bool br_image_stream(IzSwitchArchive *stream, BrImage *im) {
    *stream = (IzSwitchArchive){0};
    stream->parts.user = im;
    stream->parts.read = br_image_read;
    return im->size && nup_parts_append(&stream->parts, im->size);
}
