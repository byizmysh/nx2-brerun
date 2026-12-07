// SPDX-License-Identifier: GPL-2.0-or-later
#include "external_source.h"
#include "checked_file_io.h"
#include "romfs_header.h"
#include "nup.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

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
    IzExternalFileFound file_found;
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
int iz_external_title(const IzExternalSource *src, const char *dir, uint64_t bytes, uint64_t *title, int *kind, int *flags) {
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
    if (flags) *flags = meta[0x0c];
    *kind = !(meta[0x0c] & 1) ? 4 : id >> 56 == 4 ? 2 : 1;
    return 0;
}
static bool browse_folder(const char *name, unsigned depth) {
    if (*name == '.' || !strcasecmp(name, "System Volume Information")) return false;
    // Windows preserves complete deleted directories in the volume's recycle bin.
    return depth != 0 || (strcasecmp(name, "$Recycle.Bin") && strcasecmp(name, "RECYCLER"));
}
static bool entry(const char *name, bool dir, uint64_t bytes, void *user) {
    Walk *w = user;
    if (++w->entries > MAX_ENTRIES) { w->error = E2BIG; return false; }
    if (w->cancel && w->cancel(w->ctx)) { w->error = ECANCELED; return false; }
    if (!iz_external_component(name)) return true;
    if (!strcmp(name, "exefs")) w->exefs = dir;
    else if (!strcmp(name, "romfs.bin")) { w->image = true; w->split = dir; w->image_bytes = bytes; }
    else if (!dir && name[0] != '.' && w->file_found && !w->file_found(w->current->path, name, bytes, w->ctx)) {
        w->error = ECANCELED;
        return false;
    }
    else if (w->queue && dir && w->current->depth < MAX_DEPTH && browse_folder(name, w->current->depth)) {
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
static int image_parts(const IzExternalSource *src, const char *path, Parts *parts, uint64_t *total) {
    *parts = (Parts){0};
    *total = 0;
    int rc = src->list(src->ctx, path, part_entry, parts);
    if (parts->bad) return EBADMSG;
    if (rc) return rc;
    for (unsigned i = 0; i < parts->count; ++i) {
        uint64_t n = parts->bytes[i];
        if (!n || n > INT64_MAX - *total) return EBADMSG;
        *total += n;
    }
    return parts->count ? 0 : EBADMSG;
}
static bool part_path(char out[IZ_EXT_PATH], const char *image, unsigned index) {
    char leaf[4];
    if (index >= MAX_PARTS) return false;
    snprintf(leaf, sizeof leaf, "%02u", index);
    return join(out, image, leaf);
}
static uint64_t monotonic_ns(void) {
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) || now.tv_sec < 0) return 0;
    return (uint64_t)now.tv_sec * UINT64_C(1000000000) + (unsigned long)now.tv_nsec;
}
static int image_files(const IzExternalSource *src, const IzExternalGame *game, bool pc,
                       char image[IZ_EXT_PATH], Parts *parts) {
    if (!src || !src->read || !src->list || !game || !game->image_bytes || game->image_bytes > INT64_MAX ||
        game->parts > MAX_PARTS || !memchr(game->folder, 0, sizeof game->folder)) return EINVAL;
    if (!join(image, game->folder, "romfs.bin")) return ENAMETOOLONG;
    *parts = (Parts){.count = 1, .bytes = {game->image_bytes}};
    if (!pc && game->parts) {
        uint64_t total = 0;
        int rc = image_parts(src, image, parts, &total);
        if (rc) return rc;
        if (parts->count != game->parts || total != game->image_bytes) return ESTALE;
    }
    return 0;
}
static int read_window(const IzExternalSource *src, const char *image, const Parts *parts, bool split,
                       uint64_t offset, uint8_t *buffer, size_t count) {
    for (unsigned i = 0; i < parts->count && count; ++i) {
        uint64_t length = parts->bytes[i];
        if (offset >= length) { offset -= length; continue; }
        char part[IZ_EXT_PATH];
        if (split && !part_path(part, image, i)) return ENAMETOOLONG;
        size_t bytes = length - offset < count ? (size_t)(length - offset) : count;
        int rc = src->read(src->ctx, split ? part : image, length, offset, buffer, bytes);
        if (rc) return rc;
        buffer += bytes;
        count -= bytes;
        offset = 0;
    }
    return count ? ESTALE : 0;
}
int iz_external_sample(const IzExternalSource *src, const IzExternalGame *game, bool pc, uint8_t sample[32]) {
    enum { BLOCK = 4096, WINDOWS = 4 };
    if (!sample) return EINVAL;
    char image[IZ_EXT_PATH];
    Parts parts;
    int rc = image_files(src, game, pc, image, &parts);
    if (rc) return rc;
    Digest digest = {0};
    if (!digest_begin(&digest)) { digest_discard(&digest); return ENOMEM; }
    uint8_t block[BLOCK];
    uint64_t size = game->image_bytes;
    for (unsigned i = 0; i < WINDOWS; ++i) {
        uint64_t offset = i * BLOCK;
        if (size > WINDOWS * BLOCK) {
            const uint64_t span = size - BLOCK;
            // Floor(i * span / 3), including both ends, without overflow.
            offset = (span / (WINDOWS - 1)) * i + (span % (WINDOWS - 1)) * i / (WINDOWS - 1);
        }
        if (offset >= size) break;
        size_t count = size - offset < BLOCK ? (size_t)(size - offset) : BLOCK;
        rc = read_window(src, image, &parts, !pc && game->parts, offset, block, count);
        if (rc) break;
        if (!digest_add(&digest, block, count)) { rc = EIO; break; }
    }
    if (rc) digest_discard(&digest);
    else if (!digest_end(&digest, sample)) rc = EIO;
    return rc;
}
int iz_external_measure(const IzExternalSource *src, const IzExternalGame *game, bool pc, IzExternalSpeed *speed) {
    enum { CHUNK = 256 * 1024, MAX_READ = 8 * 1024 * 1024 };
    if (!speed) return EINVAL;
    *speed = (IzExternalSpeed){0};
    char image[IZ_EXT_PATH];
    Parts parts;
    int rc = image_files(src, game, pc, image, &parts);
    if (rc) return rc;
    const bool split = !pc && game->parts;
    void *block = malloc(CHUNK);
    if (!block) return ENOMEM;
    const uint64_t start = monotonic_ns();
    uint64_t elapsed = 0, read = 0;
    // Finish an outstanding read, then stop after two seconds or 8 MiB.
    // Preparation wraps each read to check the Back button and disconnects.
    for (unsigned i = 0; i < parts.count && !rc && read < MAX_READ && elapsed < 2000000000; ++i) {
        char part[IZ_EXT_PATH];
        const char *path = image;
        if (split) {
            if (!part_path(part, image, i)) { rc = ENAMETOOLONG; break; }
            path = part;
        }
        for (uint64_t at = 0; at < parts.bytes[i] && read < MAX_READ && elapsed < 2000000000;) {
            size_t bytes = parts.bytes[i] - at < CHUNK ? (size_t)(parts.bytes[i] - at) : CHUNK;
            if (bytes > MAX_READ - read) bytes = MAX_READ - read;
            rc = src->read(src->ctx, path, parts.bytes[i], at, block, bytes);
            if (rc) break;
            at += bytes;
            read += bytes;
            uint64_t now = monotonic_ns();
            if (!start || now <= start) { elapsed=0; goto finish; }
            elapsed = now - start;
        }
    }
finish:
    free(block);
    if (!rc && elapsed) {
        speed->bytes = read;
        speed->elapsed_ns = elapsed;
        speed->mib_per_sec = (double)read / (1024.0 * 1024.0) * (1e9 / (double)elapsed);
        speed->measured = true;
    }
    return rc;
}
static int probe(const IzExternalSource *src, Walk *w, IzExternalGame *game) {
    const char *dir = w->current->path;
    char path[IZ_EXT_PATH];
    Code code = {0};
    if (!join(path, dir, "exefs")) return EBADMSG;
    int rc = src->list(src->ctx, path, code_entry, &code);
    if (rc) return rc;
    if (!code.main || !code.npdm) return EBADMSG;
    rc = iz_external_title(src, dir, code.npdm, &game->title, &game->kind, NULL);
    if (rc) return rc;
    if (!join(path, dir, "romfs.bin")) return EBADMSG;
    unsigned char head[80];
    uint64_t total = w->image_bytes;
    if (w->split) {
        Parts parts = {0};
        rc = image_parts(src, path, &parts, &total);
        if (rc) return rc;
        size_t used = 0;
        for (unsigned i = 0; i < parts.count; ++i) {
            uint64_t size = parts.bytes[i];
            if (used < sizeof head) {
                char part[IZ_EXT_PATH];
                if (!part_path(part, path, i)) return EBADMSG;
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
                     bool (*found)(const IzExternalGame *, void *), IzExternalFileFound file_found,
                     void *ctx, unsigned *invalid) {
    if (!src || !src->list || !src->read || !found || !invalid) return EINVAL;
    *invalid = 0;
    Folder *queue = calloc(MAX_DIRS, sizeof *queue);
    if (!queue) return ENOMEM;
    Walk walk = {.queue = queue, .tail = 1, .ctx = ctx, .cancel = cancelled, .file_found = file_found};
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
