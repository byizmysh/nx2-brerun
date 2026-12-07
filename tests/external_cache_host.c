// Exercise actual cache publication on a temporary filesystem, using an in-memory remote game.
#include "external_cache.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static const uint64_t game_id = UINT64_C(0x0100000000021000);
static unsigned char npdm[192], code[283456];
static int phase, read_count, fault;
static size_t usb_bytes_staged;
enum { NORMAL, SPACE, DISCONNECT, USB_REMOVED, FILE_CHANGED, MORE_FILES, CUT, SYNCFAIL, PORTABLE_CANCEL };
size_t __real_fwrite(const void *, size_t, size_t, FILE *);
size_t __wrap_fwrite(const void *p, size_t size, size_t n, FILE *f) {
    if (fault == SPACE) {
        errno = ENOSPC;
        return 0;
    }
    size_t written = __real_fwrite(p, size, n, f);
    if (fault == USB_REMOVED) usb_bytes_staged += size * written;
    return written;
}
int __real_fsync(int);
int __wrap_fsync(int fd) {
    if (fault == SYNCFAIL) {
        errno = EIO;
        return -1;
    }
    return __real_fsync(fd);
}
static int list(void *ctx, const char *path, IzExternalVisit visit, void *user) {
    (void)ctx;
    if (!strcmp(path, "/game")) {
        ++phase;
        assert(visit("romfs.bin", false, 0x1000000000ull, user));
        assert(visit("exefs", true, 0, user));
        if (!visit("info.txt", false, 5, user)) return ECANCELED;
        // A regular file with an arbitrary name cannot overwrite the cache descriptor or recovery metadata.
        assert(visit("../../injected", false, 4, user));
        if (fault == MORE_FILES && phase > 1) assert(visit("icon.png", false, 1, user));
    } else {
        assert(!strcmp(path, "/game/exefs"));
        if (!visit("main.npdm", false, sizeof npdm, user) || !visit("main", false, sizeof code, user)) return ECANCELED;
        assert(visit("subsdk0.stub.nx2", false, 1, user));
    }
    return 0;
}
static int source_read(void *ctx, const char *path, uint64_t expected, uint64_t at, void *out, size_t bytes) {
    (void)ctx;
    const void *p = NULL;
    size_t n = 0;
    if (!strcmp(path, "/game/info.txt")) {
        p = "world";
        n = 5;
    } else if (!strcmp(path, "/game/exefs/main.npdm")) {
        p = npdm;
        n = sizeof npdm;
    } else if (!strcmp(path, "/game/exefs/main")) {
        p = code;
        n = sizeof code;
    } else
        abort();
    assert(n == expected && at <= n && bytes <= n - at);
    if (fault == USB_REMOVED && usb_bytes_staged && p == code && at) return EIO;
    ++read_count;
    if (read_count == 6) {
        if (fault == DISCONNECT) return ECONNRESET;
        if (fault == PORTABLE_CANCEL) return ECANCELED;
        if (fault == CUT) _exit(77);
    }
    memcpy(out, (const unsigned char *)p + at, bytes);
    if (fault == FILE_CHANGED && read_count == 6) ((unsigned char *)out)[0] ^= 1;
    return 0;
}
static int run(const char *root, uint64_t title, char out[512]) {
    const IzExternalSource src = {.list = list, .read = source_read};
    read_count = phase = 0;
    int rc = iz_external_cache(&src, "/game", title, root, out, 512);
    assert((rc == 0) == (out[0] != 0));
    return rc;
}
static void pathjoin(char out[640], const char *base, const char *leaf) {
    assert(snprintf(out, 640, "%s/%s", base, leaf) < 640);
}
static void content(const char *folder, unsigned char first) {
    char path[640];
    pathjoin(path, folder, "exefs/main");
    FILE *f = fopen(path, "rb");
    assert(f);
    assert(fgetc(f) == first);
    assert(!fclose(f));
}
int main(void) {
    assert(!mkdir("cache", 0700));
    memcpy(npdm, "META", 4);
    npdm[0x0c] = 1;
    npdm[0x70] = 128;
    npdm[0x74] = 64;
    memcpy(npdm + 128, "ACI0", 4);
    memcpy(npdm + 144, &game_id, 8);
    memset(code, 49, sizeof code);
    char orig[512], other[512], out[512], path[640];
    assert(!run("cache", game_id, orig));
    content(orig, 49);
    pathjoin(path, orig, "exefs/main");
    struct stat s;
    assert(!stat(path, &s));
    ino_t ino = s.st_ino;
    assert(!run("cache", game_id, out) && !strcmp(out, orig));
    assert(!stat(path, &s) && s.st_ino == ino);
    assert(run("cache", game_id + 0x1000, out) == EINVAL);
    code[0]++;
    assert(!run("cache", game_id, other) && strcmp(other, orig));
    content(other, 50);
    content(orig, 49);
    code[0]++;
    for (fault = SPACE; fault <= PORTABLE_CANCEL; ++fault) {
        if (fault == CUT) {
            pid_t pid = fork();
            assert(pid >= 0);
            if (!pid) {
                run("cache", game_id, out);
                _exit(3);
            }
            int status;
            assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 77);
        } else {
            int rc = run("cache", game_id, out);
            assert(rc);
            if (fault == SPACE) assert(rc == ENOSPC);
            if (fault == DISCONNECT) assert(rc == ECONNRESET);
            if (fault == USB_REMOVED) assert(rc == EIO && usb_bytes_staged > 0 && usb_bytes_staged < sizeof code);
            if (fault == PORTABLE_CANCEL) assert(rc == ECANCELED);
        }
        content(orig, 49);
        content(other, 50);
    }
    fault = NORMAL;
    assert(!run("cache", game_id, out));
    content(out, 51);
    pathjoin(path, out, "foreign");
    FILE *f = fopen(path, "wb");
    assert(f && fputs("keep", f) >= 0 && !fclose(f));
    assert(run("cache", game_id, other) == EEXIST && !access(path, F_OK));
    assert(!unlink(path));
    pathjoin(path, out, "exefs/main");
    f = fopen(path, "r+b");
    assert(f && fputc('Z', f) != EOF && !fclose(f));
    assert(run("cache", game_id, other) != 0);
    content(out, 'Z');
    assert(!unlink(path));
    assert(!symlink("/dev/null", path));
    assert(run("cache", game_id, other) != 0);
    puts("External cache: verified reuse, distinct generations, changed sources, wrong title, short storage, "
         "cancellation, failure, process cutoff, conflicts and symlinks passed.");
}
