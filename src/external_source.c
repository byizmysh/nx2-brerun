// SPDX-License-Identifier: GPL-2.0-or-later
#include "external_source.h"
#include "romfs_header.h"
#include "nup.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MAX_DIRS = 2048, MAX_ENTRIES = 100000, MAX_DEPTH = 4, MAX_PARTS = 64 };
typedef struct { char path[IZ_EXT_PATH]; unsigned depth; } Folder;
typedef struct {
    Folder *queue;
    size_t tail, entries;
    const Folder *current;
    bool exefs, image, split;
    uint64_t image_bytes;
    int error;
    bool (*cancel)(void *);
    void *ctx;
} Walk;
bool iz_external_component(const char *name) {
    if (!name || !*name) return false;
    size_t n = strnlen(name, 256);
    if (n == 256 || name[n-1] == '.' || name[n-1] == ' ') return false;
    for (size_t i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)name[i];
        if (c < 32 || c == 127 || strchr("/\\:\"<>|*?;#=", c)) return false;
    }
    return true;
}
static bool join(char out[IZ_EXT_PATH], const char *dir, const char *leaf) {
    int n = snprintf(out, IZ_EXT_PATH, "%s/%s", strcmp(dir, "/") ? dir : "", leaf);
    return n >= 0 && n < IZ_EXT_PATH;
}
int iz_external_title(const IzExternalSource *src, const char *dir, uint64_t bytes, uint64_t *title, int *kind) {
    unsigned char meta[128], aci[24];
    char path[IZ_EXT_PATH];
    *title = 0; *kind = 0;
    if (bytes < sizeof meta || !join(path, dir, "exefs/main.npdm")) return EBADMSG;
    int rc = src->read(src->ctx, path, bytes, 0, meta, sizeof meta);
    if (rc) return rc;
    uint32_t offset = iz_le32(meta + 0x70), length = iz_le32(meta + 0x74);
    if (memcmp(meta, "META", 4) || offset < sizeof meta || offset > bytes ||
        length < sizeof aci || length > bytes - offset) return EBADMSG;
    rc = src->read(src->ctx, path, bytes, offset, aci, sizeof aci);
    if (rc) return rc;
    uint64_t id = iz_le64(aci + 16) & ~UINT64_C(0xfff);
    if (memcmp(aci, "ACI0", 4) || !id || (id >> 56 != 1 && id >> 56 != 4)) return EBADMSG;
    *title = id;
    *kind = !(meta[0x0c] & 1) ? 4 : id >> 56 == 4 ? 2 : 1;
    return 0;
}
static bool entry(const char *name, bool dir, uint64_t bytes, void *user) {
    Walk *w = user;
    if (++w->entries > MAX_ENTRIES) { w->error = E2BIG; return false; }
    if (w->cancel && w->cancel(w->ctx)) { w->error = ECANCELED; return false; }
    if (!iz_external_component(name)) return true;
    if (!strcmp(name, "exefs")) w->exefs = dir;
    else if (!strcmp(name, "romfs.bin")) { w->image = true; w->split = dir; w->image_bytes = bytes; }
    else if (w->queue && dir && w->current->depth < MAX_DEPTH && *name != '.' && strcmp(name, "System Volume Information")) {
        if (w->tail >= MAX_DIRS) { w->error = E2BIG; return false; }
        Folder *f = &w->queue[w->tail];
        if (join(f->path, w->current->path, name)) {
            f->depth = w->current->depth + 1;
            ++w->tail;
        }
    }
    return true;
}
typedef struct { bool main; uint64_t npdm; } Code;
static bool code_entry(const char *name, bool dir, uint64_t bytes, void *user) {
    Code *code = user;
    if (!dir && !strcmp(name, "main")) code->main = bytes > 0;
    if (!dir && !strcmp(name, "main.npdm")) code->npdm = bytes;
    return true;
}
typedef struct { uint64_t bytes[MAX_PARTS]; unsigned count; bool bad; } Parts;
static bool part_entry(const char *name, bool dir, uint64_t bytes, void *user) {
    Parts *p = user;
    if (strlen(name) != 2 || name[0] < '0' || name[0] > '9' || name[1] < '0' || name[1] > '9' || dir || !bytes) {
        p->bad = true;
        return false;
    }
    unsigned part = (unsigned)(10 * (name[0]-'0') + name[1]-'0');
    if (part >= MAX_PARTS || p->bytes[part]) { p->bad = true; return false; }
    p->bytes[part] = bytes;
    ++p->count;
    return true;
}
static int probe(const IzExternalSource *src, Walk *w, IzExternalGame *game) {
    const char *dir = w->current->path;
    char path[IZ_EXT_PATH];
    Code code = {0};
    if (!join(path, dir, "exefs")) return EBADMSG;
    int rc = src->list(src->ctx, path, code_entry, &code);
    if (rc) return rc;
    if (!code.main || !code.npdm) return EBADMSG;
    rc = iz_external_title(src, dir, code.npdm, &game->title, &game->kind);
    if (rc) return rc;
    if (!join(path, dir, "romfs.bin")) return EBADMSG;
    unsigned char head[80];
    uint64_t total = w->image_bytes;
    if (w->split) {
        Parts parts = {0};
        rc = src->list(src->ctx, path, part_entry, &parts);
        if (parts.bad) return EBADMSG;
        if (rc) return rc;
        total = 0;
        size_t used = 0;
        for (unsigned i = 0; i < parts.count; ++i) {
            uint64_t size = parts.bytes[i];
            if (!size || size > INT64_MAX - total) return EBADMSG;
            total += size;
            if (used < sizeof head) {
                char part[IZ_EXT_PATH], leaf[4];
                snprintf(leaf, sizeof leaf, "%02u", i % MAX_PARTS);
                if (!join(part, path, leaf)) return EBADMSG;
                size_t n = sizeof head - used;
                if (size < n) n = (size_t)size;
                rc = src->read(src->ctx, part, size, 0, head + used, n);
                if (rc) return rc;
                used += n;
            }
        }
        if (used != sizeof head) return EBADMSG;
        game->parts = parts.count;
    } else {
        if (total < sizeof head || total > INT64_MAX) return EBADMSG;
        rc = src->read(src->ctx, path, total, 0, head, sizeof head);
        if (rc) return rc;
    }
    if (!romfs_image_fits(head, total)) return EBADMSG;
    strcpy(game->folder, dir);
    game->image_bytes = total;
    game->npdm_bytes = code.npdm;
    return 0;
}
int iz_external_game_at(const IzExternalSource *src, const char *folder, IzExternalGame *game) {
    if (!src || !src->list || !src->read || !folder || !game || folder[0] != '/') return EINVAL;
    *game = (IzExternalGame){0};
    const size_t n = strnlen(folder, IZ_EXT_PATH);
    if (!n || n == IZ_EXT_PATH || (n > 1 && folder[n-1] == '/')) return EINVAL;
    Folder selected = {0};
    strcpy(selected.path, folder);
    for (char *p = selected.path + 1; *p;) {
        char *slash = strchr(p, '/');
        if (slash) *slash = 0;
        if (!iz_external_component(p)) return EINVAL;
        if (!slash) break;
        *slash = '/'; p = slash + 1;
    }
    Walk walk = {.current = &selected};
    int rc = src->list(src->ctx, selected.path, entry, &walk);
    if (walk.error || rc) return walk.error ? walk.error : rc;
    if (!walk.exefs || !walk.image) return ENOENT;
    return probe(src, &walk, game);
}
int iz_external_scan(const IzExternalSource *src, bool (*cancelled)(void *),
                     bool (*found)(const IzExternalGame *, void *), void *ctx, unsigned *invalid) {
    if (!src || !src->list || !src->read || !found || !invalid) return EINVAL;
    *invalid = 0;
    Folder *queue = calloc(MAX_DIRS, sizeof *queue);
    if (!queue) return ENOMEM;
    Walk walk = {.queue = queue, .tail = 1, .ctx = ctx, .cancel = cancelled};
    strcpy(queue[0].path, "/");
    int rc = 0;
    for (size_t i = 0; i < walk.tail; ++i) {
        walk.current = &queue[i];
        if (cancelled && cancelled(ctx)) { rc = ECANCELED; break; }
        walk.image = walk.exefs = walk.split = false;
        size_t tail = walk.tail;
        rc = src->list(src->ctx, walk.current->path, entry, &walk);
        if (walk.error) rc = walk.error;
        if (rc) break;
        if (!walk.exefs || !walk.image) continue;
        walk.tail = tail;
        IzExternalGame game = {0};
        rc = probe(src, &walk, &game);
        if (rc == EBADMSG) { ++*invalid; rc = 0; continue; }
        if (rc) break;
        if (!found(&game,ctx)) { rc = ECANCELED; break; }
    }
    free(queue);
    return rc;
}
