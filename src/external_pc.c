// SPDX-License-Identifier: GPL-2.0-or-later
#include "external_pc.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    IzPcReader reader;
    char file[IZ_EXT_PATH];
} PcSource;
static bool cancelled(PcSource *pc) { return pc->reader.cancel && pc->reader.cancel(pc->reader.user); }

typedef struct {
    PcSource *pc;
    IzExternalVisit visit;
    void *user;
} Listing;
static bool entry(const char *name, bool dir, uint64_t size, void *ctx) {
    Listing *listing = ctx;
    return !cancelled(listing->pc) && listing->visit(name, dir, size, listing->user);
}
static int list(void *ctx, const char *path, IzExternalVisit visit, void *user) {
    PcSource *pc = ctx;
    if (!visit) return EINVAL;
    if (cancelled(pc)) return ECANCELED;
    Listing visitor = {pc, visit, user};
    int rc = iz_pc_list(&pc->reader, path, entry, &visitor);
    return !rc && cancelled(pc) ? ECANCELED : rc;
}
static int read_file(void *ctx, const char *path, uint64_t expected, uint64_t offset, void *out, size_t size) {
    PcSource *pc = ctx;
    if (!path || (!out && size) || offset > expected || size > expected - offset) return EINVAL;
    if (cancelled(pc)) return ECANCELED;
    // Offset zero starts a new verification/copy pass even if the same path
    // is still open. This also sees a file replaced between the two passes.
    if (!offset || !pc->reader.file_open || strcmp(pc->file, path)) {
        pc->file[0] = 0;
        uint64_t actual = 0;
        int rc = iz_pc_open(&pc->reader, path, &actual);
        if (rc) return rc;
        if (actual != expected) return ESTALE;
        strcpy(pc->file, path); // validated to IZ_PC_PATH_MAX by iz_pc_open
    }
    if (expected != pc->reader.size) return ESTALE;
    unsigned char *next = out;
    while (size) {
        if (cancelled(pc)) return ECANCELED;
        size_t piece = size < 256 * 1024 ? size : 256 * 1024;
        int rc = iz_pc_read(&pc->reader, offset, next, piece);
        if (rc) return rc;
        offset += piece;
        size -= piece;
        next += piece;
    }
    return cancelled(pc) ? ECANCELED : 0;
}
int iz_pc_source_open(IzExternalSource *source, const char *endpoint, bool (*cancel)(void *), void *ctx,
                      char resolved_endpoint[IZ_PC_HOST_CAP]) {
    if (!source || !resolved_endpoint) return EINVAL;
    if (source->ctx || source->read || source->list) return EBUSY;
    // The calling UI may reuse resolved_endpoint as the endpoint to reopen.
    char host[IZ_PC_HOST_CAP] = {0};
    if (endpoint && *endpoint) {
        if (strnlen(endpoint, sizeof host) >= sizeof host) {
            resolved_endpoint[0] = 0;
            return EINVAL;
        }
        strcpy(host, endpoint);
    }
    resolved_endpoint[0] = 0;
    if (cancel && cancel(ctx)) return ECANCELED;
    PcSource *pc = calloc(1, sizeof *pc);
    if (!pc) return ENOMEM;
    pc->reader = (IzPcReader)IZ_PC_READER_INIT;
    pc->reader.cancel = cancel;
    pc->reader.user = ctx;
    int rc = host[0] ? 0 : iz_pc_discover_for_reader(&pc->reader, host);
    if (!rc && cancelled(pc)) rc = ECANCELED;
    if (!rc) rc = iz_pc_endpoint(host, host);
    if (!rc) rc = iz_pc_connect(&pc->reader, host);
    if (!rc && cancelled(pc)) rc = ECANCELED;
    if (rc) {
        iz_pc_close(&pc->reader);
        free(pc);
        return rc;
    }
    *source = (IzExternalSource){.ctx = pc, .list = list, .read = read_file};
    strcpy(resolved_endpoint, host);
    return 0;
}
void iz_pc_source_close(IzExternalSource *source) {
    if (!source || !source->ctx) return;
    PcSource *pc = source->ctx;
    iz_pc_close(&pc->reader);
    free(pc);
    *source = (IzExternalSource){0};
}
