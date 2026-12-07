// SPDX-License-Identifier: GPL-2.0-or-later
#include "external_image.h"
#include "../pc_reader.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

static int image_path(const IzExternalGame *g, bool pc, char out[IZ_EXT_PATH]) {
    if (!g || !g->title || !g->npdm_bytes || g->image_bytes < 80 || g->image_bytes > INT64_MAX || g->parts > 64 ||
        g->folder[0] != '/' || strnlen(g->folder, sizeof g->folder) == sizeof g->folder) return EINVAL;
    const char *part = g->folder + 1;
    while (*part) {
        size_t n = strcspn(part, "/");
        char name[256];
        if (!n || n >= sizeof name) return EINVAL;
        memcpy(name, part, n);
        name[n] = 0;
        if (!iz_external_component(name)) return EINVAL;
        part += n;
        if (*part) {
            ++part;
            if (!*part) return EINVAL;
        }
    }
    int written = snprintf(out, IZ_EXT_PATH, "%s/romfs.bin", g->folder[1] ? g->folder : "");
    // The ini reader has 0x301 bytes including the scheme and NUL. The USB
    // image reader formats each filename in a 300-byte local buffer.
    if (written < 0 || written + 4 >= IZ_EXT_PATH || (!pc && written + (g->parts ? 3 : 0) >= 300))
        return ENAMETOOLONG;
    return 0;
}

typedef struct {
    const IzExternalGame *game;
    bool found;
    int error;
} Layout;
static bool inspect(const char *name, bool directory, uint64_t size, void *ctx) {
    Layout *view = ctx;
    // The external host consumes the full image and the locally staged code.
    // These optional siblings would otherwise be silently left on the source.
    static const char *const adjunct[] = {"romfs", "romfs.layer.bin", "exefs_patches", "exefs.nsp", "ngc-sdk.nso"};
    for (size_t i = 0; i < sizeof adjunct / sizeof *adjunct; ++i) {
        if (!strcasecmp(name, adjunct[i])) { view->error = ENOTSUP; return false; }
    }
    if (!strcasecmp(name, "romfs.bin")) {
        if (view->found || strcmp(name, "romfs.bin") || directory != (view->game->parts > 0) ||
            (!directory && size != view->game->image_bytes)) {
            view->error = ESTALE;
            return false;
        }
        view->found = true;
    }
    return true;
}
int iz_external_image_layout(const IzExternalSource *src, const IzExternalGame *g, bool pc) {
    if (!src || !src->list || !src->read) return EINVAL;
    char path[IZ_EXT_PATH];
    int rc = image_path(g, pc, path);
    if (rc) return rc;
    Layout view = {.game = g};
    rc = src->list(src->ctx, g->folder, inspect, &view);
    if (view.error || rc) return view.error ? view.error : rc;
    if (!view.found) return ENOENT;
    // Official Companion exposes a split image as one file. Another server
    // listing a real directory must still serve the combined bytes at that
    // directory's path, as the host opens exactly one network image.
    if (pc && g->parts) {
        unsigned char byte;
        return src->read(src->ctx, path, g->image_bytes, 0, &byte, 1);
    }
    return 0;
}

int iz_external_image_plan(IzRomfsPaths *plan, IzPathHost *grant, const IzExternalGame *g, const char *endpoint) {
    if (!plan) return EINVAL;
    const char *section = "\n[romfs]\n";
    size_t section_size = strlen(section);
    if (plan->fallback || plan->dirs || plan->size >= sizeof plan->text || plan->size < section_size ||
        plan->text[plan->size] || memcmp(plan->text + plan->size - section_size, section, section_size)) {
        plan->fallback = "the external image needs a new RomFS configuration";
        return EINVAL;
    }
    char path[IZ_EXT_PATH], host[IZ_PC_HOST_CAP];
    int rc = image_path(g, endpoint != NULL, path);
    if (!rc && endpoint) rc = iz_pc_endpoint(endpoint, host);
    if (!rc) rc = iz_external_image_check(grant);
    if (rc) {
        plan->fallback = "the external image path or its active host could not be confirmed";
        return rc;
    }
    size_t room = sizeof plan->text - plan->size;
    int n = endpoint ? snprintf(plan->text + plan->size, room, "image = net:%s\nreplace = 1\nnet_host = %s\n", path, host) :
                       snprintf(plan->text + plan->size, room, "image = usb:%s\nreplace = 1\nusb_urb = 4096\nusb_urbs = 4\n", path);
    if (n < 0 || (size_t)n >= room) {
        plan->text[plan->size] = 0;
        plan->fallback = "the external image path exceeds the configuration size limit";
        return E2BIG;
    }
    plan->size += (size_t)n;
    return 0;
}
