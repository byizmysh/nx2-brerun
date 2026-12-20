// SPDX-License-Identifier: GPL-2.0-or-later
#include "external_browser_backend.h"
#include "external_cache.h"
#include "external_pc.h"
#include "usb_source.h"
#include "layered/external_image.h"
#include "layered/bridge.h"
#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#ifdef __SWITCH__
#include <switch.h>
#endif

typedef struct {
    IzExternalSource device;
    bool (*cancel)(void *);
    void *user;
} Connection;

static bool stopped(const Connection *c) { return c->cancel && c->cancel(c->user); }

typedef struct {
    Connection *connection;
    IzExternalVisit visit;
    void *user;
} Visitor;

static bool visit_entry(const char *name, bool dir, uint64_t size, void *ctx) {
    Visitor *v = ctx;
    return !stopped(v->connection) && v->visit(name, dir, size, v->user);
}
static int list(void *ctx, const char *path, IzExternalVisit visit, void *user) {
    Connection *c = ctx;
    if (stopped(c)) return ECANCELED;
    Visitor v = {c, visit, user};
    int rc = c->device.list(c->device.ctx, path, visit_entry, &v);
    return !rc && stopped(c) ? ECANCELED : rc;
}
static int read_file(void *ctx, const char *path, uint64_t expected, uint64_t offset, void *out, size_t size) {
    Connection *c = ctx;
    if (stopped(c)) return ECANCELED;
    int rc = c->device.read(c->device.ctx, path, expected, offset, out, size);
    return !rc && stopped(c) ? ECANCELED : rc;
}
static int connect_device(Connection *c, IzExternalKind kind, const char *endpoint, char resolved[22]) {
    if (stopped(c)) return ECANCELED;
    if (kind == IZ_EXTERNAL_PC) return iz_pc_source_open(&c->device, endpoint, c->cancel, c->user, resolved);
    if (kind == IZ_EXTERNAL_USB) return iz_usb_source_open_cancellable(&c->device, c->cancel, c->user);
    return EINVAL;
}
static int disconnect_device(Connection *c, IzExternalKind kind, int result) {
    if (kind == IZ_EXTERNAL_PC)
        iz_pc_source_close(&c->device);
    else if (kind == IZ_EXTERNAL_USB && iz_usb_source_close(&c->device) == ENOTRECOVERABLE)
        return ENOTRECOVERABLE;
    return result;
}
int iz_external_browse(IzExternalKind kind, const char *endpoint, bool (*cancel)(void *),
                       bool (*found)(const IzExternalGame *, void *), IzExternalFileFound file_found,
                       void *ctx, unsigned *invalid, char resolved[22]) {
    if (!invalid || !resolved) return EINVAL;
    *invalid = 0;
    char address[22] = {0};
    Connection c = {.cancel = cancel, .user = ctx};
    int rc = found ? connect_device(&c, kind, endpoint, address) : EINVAL;
    if (!rc) {
        IzExternalSource source = {.ctx = &c, .list = list, .read = read_file};
        rc = iz_external_scan(&source, cancel, found, file_found, ctx, invalid);
        rc = disconnect_device(&c, kind, rc);
    }
    strcpy(resolved, rc ? "" : address);
    return rc;
}
static int same_game(const IzExternalSource *src, const IzExternalGame *expected, bool pc) {
    IzExternalGame actual = {0};
    int rc = iz_external_game_at(src, expected->folder, &actual);
    if (rc) return rc;
    if (actual.title != expected->title || actual.kind != expected->kind || actual.npdm_bytes != expected->npdm_bytes ||
        actual.parts != expected->parts || actual.image_bytes != expected->image_bytes)
        return ESTALE;
    return iz_external_image_layout(src, &actual, pc);
}
int iz_external_read_options(IzExternalKind kind, const char *endpoint, const IzExternalGame *game,
                             bool (*cancel)(void *), void *ctx, IzExternalOptions *out) {
    if (!game || !out || !game->title || !memchr(game->folder, 0, sizeof game->folder) ||
        (kind == IZ_EXTERNAL_PC && (!endpoint || !*endpoint))) return EINVAL;
    Connection c = {.cancel = cancel, .user = ctx};
    char address[22] = {0};
    int rc = connect_device(&c, kind, endpoint, address);
    if (rc) return rc;
    IzExternalSource source = {.ctx = &c, .list = list, .read = read_file};
    rc = iz_layered_external_options_metadata(&source, game, out);
    rc = disconnect_device(&c, kind, rc);
    return rc;
}

static int ensure_directory(const char *path) {
    if (mkdir(path, 0700) && errno != EEXIST) return errno;
    struct stat st;
    if (lstat(path, &st)) return errno;
    return S_ISDIR(st.st_mode) ? 0 : ENOTDIR;
}
static IzExternalLink active_pc_link(void) {
#ifdef __SWITCH__
    if (R_FAILED(nifmInitialize(NifmServiceType_User))) return IZ_EXT_LINK_UNKNOWN;
    NifmInternetConnectionType type = 0;
    u32 strength = 0;
    NifmInternetConnectionStatus status = 0;
    Result rc = nifmGetInternetConnectionStatus(&type, &strength, &status);
    nifmExit();
    if (R_SUCCEEDED(rc) && type == NifmInternetConnectionType_WiFi) return IZ_EXT_LINK_WIFI;
    if (R_SUCCEEDED(rc) && type == NifmInternetConnectionType_Ethernet) return IZ_EXT_LINK_WIRED;
#endif
    return IZ_EXT_LINK_UNKNOWN;
}
int iz_external_prepare_measured(IzExternalKind kind, const char *endpoint, IzExternalGame *game,
                                 bool (*cancel)(void *), void *ctx, char *out, size_t capacity,
                                 IzExternalSpeed *speed) {
    if (speed) *speed = (IzExternalSpeed){0};
    if (!out || !capacity) return EINVAL;
    out[0] = 0;
    if (!game || !game->title || !memchr(game->folder, 0, sizeof game->folder) ||
        (kind == IZ_EXTERNAL_PC && (!endpoint || !*endpoint)))
        return EINVAL;
    if (lfs_in_place()) return EBUSY;
    Connection c = {.cancel = cancel, .user = ctx};
    char address[22] = {0};
    int rc = connect_device(&c, kind, endpoint, address);
    if (rc) return rc;
    IzExternalSource source = {.ctx = &c, .list = list, .read = read_file};
    rc = same_game(&source, game, kind == IZ_EXTERNAL_PC);
    if (!rc && lfs_in_place()) rc = EBUSY;
    if (!rc && speed) {
        rc = iz_external_measure(&source, game, kind == IZ_EXTERNAL_PC, speed);
        if (!rc && kind == IZ_EXTERNAL_PC) speed->link = active_pc_link();
    }
    if (!rc) rc = ensure_directory("sdmc:/switch");
    if (!rc) rc = ensure_directory(IZ_EXTERNAL_CACHE_PARENT);
    if (!rc) rc = ensure_directory(IZ_EXTERNAL_CACHE_ROOT);
    if (!rc) rc = iz_external_cache_cancellable(&source, game->folder, game->title, IZ_EXTERNAL_CACHE_ROOT, out, capacity, cancel, ctx);
    if (!rc) rc = same_game(&source, game, kind == IZ_EXTERNAL_PC);
    uint8_t sample[32];
    if (!rc) rc = iz_external_sample(&source, game, kind == IZ_EXTERNAL_PC, sample);
    if (!rc && stopped(&c)) rc = ECANCELED;
    if (!rc && lfs_in_place()) rc = EBUSY;
    rc = disconnect_device(&c, kind, rc);
    if (rc) {
        out[0] = 0;
        if (speed) *speed = (IzExternalSpeed){0};
    } else {
        memcpy(game->sample, sample, sizeof sample);
        game->sampled = true;
    }
    return rc;
}
int iz_external_prepare(IzExternalKind kind, const char *endpoint, IzExternalGame *game,
                        bool (*cancel)(void *), void *ctx, char *out, size_t capacity) {
    return iz_external_prepare_measured(kind, endpoint, game, cancel, ctx, out, capacity, NULL);
}
int iz_external_recheck_for_launch(IzExternalKind kind, const char *endpoint, const IzExternalGame *game,
                                   const char *home, bool (*cancel)(void *), void *ctx) {
    if (!game || !game->sampled || !memchr(game->folder, 0, sizeof game->folder) || !iz_external_cache_path(home, game->title) ||
        (kind == IZ_EXTERNAL_PC && (!endpoint || !*endpoint))) return EINVAL;
    if (lfs_in_place()) return EBUSY;
    Connection c = {.cancel = cancel, .user = ctx};
    char address[22] = {0};
    int rc = connect_device(&c, kind, endpoint, address);
    if (rc) return rc;
    IzExternalSource source = {.ctx = &c, .list = list, .read = read_file};
    rc = same_game(&source, game, kind == IZ_EXTERNAL_PC);
    if (!rc) rc = iz_external_cache_matches_source(&source, game->folder, home, game->title);
    if (!rc) rc = same_game(&source, game, kind == IZ_EXTERNAL_PC);
    uint8_t sample[32];
    if (!rc) rc = iz_external_sample(&source, game, kind == IZ_EXTERNAL_PC, sample);
    if (!rc && memcmp(game->sample, sample, sizeof sample)) rc = ESTALE;
    if (!rc && stopped(&c)) rc = ECANCELED;
    if (!rc && lfs_in_place()) rc = EBUSY;
    rc = disconnect_device(&c, kind, rc);
    return rc;
}
