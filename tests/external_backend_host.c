// SPDX-License-Identifier: GPL-2.0-or-later
#include "external_browser_backend.h"
#include "external_cache.h"
#include "external_pc.h"
#include "usb_source.h"
#include "layered/external_image.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const uint64_t id = UINT64_C(0x040000000000a000);
static unsigned char image[256], npdm[192], code[1350000];
static IzExternalGame selected;
static int opened, closed, outside_folder, layout_checks, journal_checks, visited;
static bool cancelled, pc_active;
enum Fault {
    OK,
    JOURNAL_NOW,
    JOURNAL_AFTER_PROBE,
    JOURNAL_AFTER_CACHE,
    LAYOUT_ERROR,
    CHANGED_LAYOUT,
    CANCEL_IN_READ,
    LOST_DEVICE,
    NO_DEVICE,
    FAIL_OPEN,
    LOCAL_CANCEL
} fault;
static unsigned local_reads_after_cancel;
size_t __real_fread(void *, size_t, size_t, FILE *);
size_t __wrap_fread(void *p, size_t size, size_t n, FILE *f) {
    if (fault == LOCAL_CANCEL && n * size >= 16384) {
        if (cancelled) ++local_reads_after_cancel;
        cancelled = true;
    }
    return __real_fread(p, size, n, f);
}
static bool stopping(void *ctx) {
    (void)ctx;
    return cancelled;
}
static int walk(void *ctx, const char *path, IzExternalVisit visit, void *user) {
    (void)ctx;
#define ADD(n, d, s)                                                                                                   \
    do {                                                                                                               \
        if (!visit(n, d, s, user)) return ECANCELED;                                                                   \
    } while (0)
    if (!strcmp(path, "/")) {
        ++outside_folder;
        ADD("ordinary", true, 0);
        ADD("group", true, 0);
    } else if (!strcmp(path, "/group")) {
        ++outside_folder;
        ADD("game", true, 0);
    } else if (!strcmp(path, "/ordinary")) {
        ++outside_folder;
    } else if (!strcmp(path, "/group/game")) {
        ADD("romfs.bin", false, sizeof image);
        ADD("exefs", true, 0);
    } else if (!strcmp(path, "/group/game/exefs")) {
        ADD("main", false, sizeof code);
        ADD("main.npdm", false, sizeof npdm);
    } else
        return ENOENT;
    return 0;
}
static int read_file(void *ctx, const char *name, uint64_t expected, uint64_t off, void *out, size_t bytes) {
    (void)ctx;
    const unsigned char *p;
    size_t n;
    if (!strcmp(name, "/group/game/romfs.bin")) {
        p = image;
        n = sizeof image;
    } else if (!strcmp(name, "/group/game/exefs/main.npdm")) {
        p = npdm;
        n = sizeof npdm;
    } else if (!strcmp(name, "/group/game/exefs/main")) {
        p = code;
        n = sizeof code;
        if (fault == CANCEL_IN_READ) cancelled = true;
        if (fault == LOST_DEVICE) return ECONNRESET;
    } else
        return ENOENT;
    if (expected != n || off > n || bytes > n - off) return ESTALE;
    memcpy(out, p + off, bytes);
    return 0;
}
static int acquired(IzExternalSource *src, bool pc) {
    assert(!src->ctx && !src->read && !src->list);
    if (fault == NO_DEVICE) return ENODEV;
    if (fault == FAIL_OPEN) return EIO;
    ++opened;
    pc_active = pc;
    *src = (IzExternalSource){.ctx = &opened, .list = walk, .read = read_file};
    return 0;
}
int iz_pc_source_open(IzExternalSource *src, const char *endpoint, bool (*stop)(void *), void *user,
                      char resolved[22]) {
    (void)stop;
    (void)user;
    if (endpoint && *endpoint && strcmp(endpoint, "192.168.1.3:28380")) return EINVAL;
    int rc = acquired(src, true);
    if (!rc) strcpy(resolved, "192.168.1.3:28380");
    return rc;
}
int iz_usb_source_open_cancellable(IzExternalSource *src, bool (*cancel)(void *), void *user) {
    return cancel && cancel(user) ? ECANCELED : acquired(src, false);
}
static void released(IzExternalSource *src, bool pc) {
    assert(src->ctx && pc == pc_active);
    *src = (IzExternalSource){0};
    ++closed;
}
void iz_pc_source_close(IzExternalSource *src) { released(src, true); }
static int usb_close_result;
int iz_usb_source_close(IzExternalSource *src) { released(src, false); return usb_close_result; }
int lfs_in_place(void) {
    ++journal_checks;
    return fault == JOURNAL_NOW || (fault == JOURNAL_AFTER_PROBE && journal_checks >= 2) ||
           (fault == JOURNAL_AFTER_CACHE && journal_checks >= 3);
}
int iz_external_image_layout(const IzExternalSource *src, const IzExternalGame *game, bool pc) {
    assert(src->list && src->read && game->title == id && pc == pc_active);
    ++layout_checks;
    return fault == LAYOUT_ERROR || (fault == CHANGED_LAYOUT && layout_checks == 2) ? ENOTSUP : 0;
}
static bool found(const IzExternalGame *game, void *ctx) {
    (void)ctx;
    ++visited;
    selected = *game;
    return true;
}
static int prepare(IzExternalKind kind, const char *host, IzExternalGame *game, char out[512]) {
    journal_checks = layout_checks = outside_folder = 0;
    int rc = iz_external_prepare(kind, host, game, stopping, NULL, out, 512);
    assert(opened == closed && !outside_folder && (rc == 0) == (out[0] != 0));
    return rc;
}
static void put(const char *p, unsigned byte) {
    int fd = open(p, O_WRONLY | O_CREAT, 0600);
    unsigned char v = (unsigned char)byte;
    assert(fd >= 0 && write(fd, &v, 1) == 1 && close(fd) == 0);
}
int main(void) {
    memcpy(npdm, "META", 4);
    npdm[12] = 1;
    npdm[0x70] = 128;
    npdm[0x74] = 64;
    memcpy(npdm + 128, "ACI0", 4);
    for (unsigned i = 0; i < 8; i++)
        npdm[144 + i] = (unsigned char)(id >> (8 * i));
    const unsigned offsets[] = {0, 8, 24, 40, 56, 72};
    for (size_t i = 0; i < sizeof offsets / sizeof offsets[0]; ++i)
        image[offsets[i]] = 80;
    assert(mkdir("sdmc:", 0700) == 0);
    char endpoint[22] = "", out[512], saved[512], path[600];
    unsigned invalid;
    assert(iz_external_browse(IZ_EXTERNAL_PC, endpoint, stopping, found, NULL, &invalid, endpoint) == 0);
    assert(!invalid && visited == 1 && selected.title == id && selected.kind == 2 &&
           !strcmp(endpoint, "192.168.1.3:28380"));
    assert(iz_external_browse(IZ_EXTERNAL_USB, NULL, stopping, found, NULL, &invalid, out) == 0 && !*out &&
           visited == 2);
    fault = FAIL_OPEN;
    assert(iz_external_browse(IZ_EXTERNAL_PC, endpoint, stopping, found, NULL, &invalid, out) == EIO && !*out);
    fault = OK;
    assert(prepare(IZ_EXTERNAL_PC, "", &selected, out) == EINVAL);
    assert(prepare(IZ_EXTERNAL_PC, "different", &selected, out) == EINVAL);
    IzExternalGame old = selected;
    old.parts = 3;
    assert(prepare(IZ_EXTERNAL_PC, endpoint, &old, out) == ESTALE);
    old = selected;
    old.title++;
    assert(prepare(IZ_EXTERNAL_USB, NULL, &old, out) == ESTALE);
    old = selected;
    old.kind++;
    assert(prepare(IZ_EXTERNAL_USB, NULL, &old, out) == ESTALE);
    old = selected;
    old.image_bytes++;
    assert(prepare(IZ_EXTERNAL_USB, NULL, &old, out) == ESTALE);
    old = selected;
    old.npdm_bytes++;
    assert(prepare(IZ_EXTERNAL_USB, NULL, &old, out) == ESTALE);
    old = selected;
    strcpy(old.folder, "/group/../game");
    assert(prepare(IZ_EXTERNAL_USB, NULL, &old, out) == EINVAL);
    old = selected;
    strcpy(old.folder, "/group/missing");
    assert(prepare(IZ_EXTERNAL_USB, NULL, &old, out) == ENOENT);
    fault = JOURNAL_NOW;
    int start = opened;
    assert(prepare(IZ_EXTERNAL_PC, endpoint, &selected, out) == EBUSY && opened == start);
    fault = JOURNAL_AFTER_PROBE;
    assert(prepare(IZ_EXTERNAL_USB, NULL, &selected, out) == EBUSY);
    fault = LAYOUT_ERROR;
    assert(prepare(IZ_EXTERNAL_USB, NULL, &selected, out) == ENOTSUP);
    assert(access(IZ_EXTERNAL_CACHE_PARENT, F_OK) == -1 && errno == ENOENT);
    fault = OK;
    assert(symlink(".", IZ_EXTERNAL_CACHE_PARENT) == 0);
    assert(prepare(IZ_EXTERNAL_USB, NULL, &selected, out) == ENOTDIR && unlink(IZ_EXTERNAL_CACHE_PARENT) == 0);
    fault = CANCEL_IN_READ;
    assert(prepare(IZ_EXTERNAL_USB, NULL, &selected, out) == ECANCELED);
    cancelled = false;
    fault = LOST_DEVICE;
    assert(prepare(IZ_EXTERNAL_PC, endpoint, &selected, out) == ECONNRESET);
    fault = CHANGED_LAYOUT;
    assert(prepare(IZ_EXTERNAL_USB, NULL, &selected, out) == ENOTSUP);
    fault = JOURNAL_AFTER_CACHE;
    assert(prepare(IZ_EXTERNAL_PC, endpoint, &selected, out) == EBUSY);
    fault = OK;
    assert(prepare(IZ_EXTERNAL_USB, NULL, &selected, out) == 0 && layout_checks == 2);
    strcpy(saved, out);
    assert(prepare(IZ_EXTERNAL_PC, endpoint, &selected, out) == 0 && !strcmp(saved, out));
    fault = LOCAL_CANCEL;
    assert(prepare(IZ_EXTERNAL_USB, NULL, &selected, out) == ECANCELED && cancelled);
    assert(!local_reads_after_cancel);
    cancelled = false;
    fault = OK;
    strcpy(out, saved);
    IzExternalSpeed speed = {0};
    assert(!iz_external_prepare_measured(IZ_EXTERNAL_USB, NULL, &selected, stopping, NULL, out, sizeof out, &speed));
    assert(!strcmp(out, saved) && speed.measured && speed.bytes == selected.image_bytes && speed.mib_per_sec > 0);
    cancelled = true;
    assert(iz_external_prepare_measured(IZ_EXTERNAL_PC, endpoint, &selected, stopping, NULL, out, sizeof out, &speed) ==
           ECANCELED && !speed.measured && !speed.bytes && !*out);
    cancelled = false;
    strcpy(out, saved);
    assert(!iz_external_recheck_for_launch(IZ_EXTERNAL_PC, endpoint, &selected, saved, stopping, NULL));
    assert(selected.sampled);
    usb_close_result = ENOTRECOVERABLE;
    assert(iz_external_recheck_for_launch(IZ_EXTERNAL_USB, NULL, &selected, saved, NULL, NULL) == ENOTRECOVERABLE);
    usb_close_result = 0;

    image[sizeof image - 1] ^= 1;
    assert(iz_external_recheck_for_launch(IZ_EXTERNAL_PC, endpoint, &selected, saved, stopping, NULL) == ESTALE);
    image[sizeof image - 1] ^= 1;
    old = selected; old.sampled = false;
    assert(iz_external_recheck_for_launch(IZ_EXTERNAL_USB, NULL, &old, saved, stopping, NULL) == EINVAL);
    code[sizeof code - 1] ^= 1;
    assert(iz_external_recheck_for_launch(IZ_EXTERNAL_USB, NULL, &selected, saved, stopping, NULL) == ESTALE);
    assert(!iz_external_cache_verify(saved, id));
    code[sizeof code - 1] ^= 1;
    fault = NO_DEVICE;
    assert(iz_external_recheck_for_launch(IZ_EXTERNAL_USB, NULL, &selected, saved, stopping, NULL) == ENODEV);
    fault = CANCEL_IN_READ;
    assert(iz_external_recheck_for_launch(IZ_EXTERNAL_PC, endpoint, &selected, saved, stopping, NULL) == ECANCELED);
    fault = OK; cancelled = false;
    old = selected; ++old.parts;
    assert(iz_external_recheck_for_launch(IZ_EXTERNAL_PC, endpoint, &old, saved, stopping, NULL) == ESTALE);
    npdm[145] ^= 0x10;
    assert(iz_external_recheck_for_launch(IZ_EXTERNAL_USB, NULL, &selected, saved, stopping, NULL) == ESTALE);
    npdm[145] ^= 0x10;
    assert(iz_external_recheck_for_launch(IZ_EXTERNAL_PC, "", &selected, saved, stopping, NULL) == EINVAL);
    assert(rename(IZ_EXTERNAL_CACHE_ROOT, "offline") == 0);
    assert(iz_external_recheck_for_launch(IZ_EXTERNAL_USB, NULL, &selected, saved, stopping, NULL) == ENOENT);
    assert(access(IZ_EXTERNAL_CACHE_ROOT, F_OK) == -1 && errno == ENOENT);
    assert(rename("offline", IZ_EXTERNAL_CACHE_ROOT) == 0);
    assert(!iz_external_recheck_for_launch(IZ_EXTERNAL_USB, NULL, &selected, saved, stopping, NULL));
    assert(opened == closed);
    assert(iz_external_cache_path(out, id) && iz_external_cache_verify(out, id) == 0);
    assert(!iz_external_cache_path(out, id + 1) && iz_external_cache_verify(out, id + 1) == EINVAL);
    snprintf(path, sizeof path, "%s/", out);
    assert(!iz_external_cache_path(path, id));
    snprintf(path, sizeof path, "/%s", out);
    assert(!iz_external_cache_path(path, id));
    strcpy(path, out);
    path[strlen(path) - 1] = 'G';
    assert(!iz_external_cache_path(path, id));
    assert(!iz_external_cache_path("sdmc:/nx2-flow/.brerun-external-v1/../saved", id));
    snprintf(path, sizeof path, "%s/extra", out);
    put(path, 0);
    assert(iz_external_cache_verify(out, id) != 0);
    assert(unlink(path) == 0);
    snprintf(path, sizeof path, "%s/exefs/main", out);
    put(path, 1);
    assert(iz_external_cache_verify(out, id) == ESTALE);
    put(path, 0);
    assert(iz_external_cache_verify(out, id) == 0);
    char oldfile[610];
    snprintf(oldfile, sizeof oldfile, "%s.old", path);
    assert(rename(path, oldfile) == 0 && symlink(oldfile, path) == 0);
    assert(iz_external_cache_verify(out, id) != 0 && unlink(path) == 0 && rename(oldfile, path) == 0);
    const char *other = !strcmp(IZ_EXTERNAL_CACHE_PREFIX, IZ_EXTERNAL_CACHE_ROOT) ? IZ_EXTERNAL_CACHE_PREFIX "-test"
                                                                                  : IZ_EXTERNAL_CACHE_PREFIX;
    snprintf(path, sizeof path, "%s%s", other, out + strlen(IZ_EXTERNAL_CACHE_ROOT));
    assert(rename(IZ_EXTERNAL_CACHE_ROOT, other) == 0 && iz_external_cache_verify(path, id) == 0);
    puts("External browse, exact source selection, integrity, cancellation, journal guards and both cache roots "
         "passed.");
}
