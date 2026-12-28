// A real TCP connection to the reference server, confined to loopback in tests.
#include "external_cache.h"
#include "external_pc.h"
#include "usb_import.h"
#include <arpa/inet.h>
#include <assert.h>
#include <errno.h>
#include <openssl/evp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

int __real_connect(int fd, const struct sockaddr *to, socklen_t len);
int __wrap_connect(int fd, const struct sockaddr *to, socklen_t len) {
    assert(len == sizeof(struct sockaddr_in));
    struct sockaddr_in local = *(const struct sockaddr_in *)to;
    assert(local.sin_family == AF_INET && ntohl(local.sin_addr.s_addr) == 0xc0a80207);
    local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return __real_connect(fd, (const struct sockaddr *)&local, len);
}
static IzExternalGame selected;
static bool choose(const IzExternalGame *game, void *ctx) {
    unsigned *count = ctx;
    ++*count;
    selected = *game;
    return true;
}
static bool cancel(void *ctx) { return *(bool *)ctx; }
int main(int argc, char **argv) {
    assert(argc == 3);
    bool stop = true;
    char endpoint[IZ_PC_HOST_CAP];
    IzExternalSource src = {0};
    assert(iz_pc_source_open(&src, NULL, cancel, &stop, endpoint) == ECANCELED && !endpoint[0] && !src.ctx);
    stop = false;
    assert(!iz_pc_source_open(&src, argv[1], cancel, &stop, endpoint) && !strcmp(endpoint, argv[1]));
    assert(iz_pc_source_open(&src, argv[1], cancel, &stop, endpoint) == EBUSY);
    if (!strcmp(argv[2], "--split-nup") || !strcmp(argv[2], "--joined-nup")) {
        const char *name = !strcmp(argv[2], "--joined-nup") ? "/test.nup" : "/test.nup.001";
        IzUsbDumpReader *reader = NULL;
        NupSource source;
        assert(!iz_usb_nup_reader_open(&src, name, cancel, &stop, &reader, &source));
        unsigned char bytes[8];
        assert(source.size == 11 && source.read(source.user, 2, bytes, 8));
        assert(!memcmp(bytes, "23456789", sizeof bytes));
        assert(!source.read(source.user, 4, bytes, sizeof bytes));
        stop = true;
        assert(!source.read(source.user, 1, bytes, 3));
        iz_usb_nup_reader_close(reader);
        iz_pc_source_close(&src);
        return 0;
    }
    if (!strcmp(argv[2], "--wait-for-disconnect")) {
        unsigned char data[2];
        const char *path = "/set/prepared/exefs/main";
        assert(!src.read(src.ctx, path, 500111, 0, data, sizeof data));
        assert(data[0] == 0 && data[1] == 1);
        puts("READING");
        fflush(stdout);
        assert(getchar() == '\n');  // Parent has stopped the server.
        assert(src.read(src.ctx, path, 500111, 2, data, sizeof data) != 0);
        iz_pc_source_close(&src);
        assert(!src.ctx && !src.read);
        return 0;
    }
    unsigned count = 0, invalid = 99;
    assert(!iz_external_scan(&src, NULL, choose, NULL, &count, &invalid));
    assert(count == 1 && !invalid && selected.title == UINT64_C(0x0400000000001000));
    assert(!strcmp(selected.folder, "/set/prepared") && selected.image_bytes == 1000);
    IzExternalSpeed speed;
    assert(!iz_external_measure(&src, &selected, true, &speed));
    assert(speed.measured && speed.bytes == selected.image_bytes && speed.mib_per_sec > 0);
    uint8_t combined[1000], sample[32], expected_sample[32];
    unsigned digest_length = 0;
    assert(!src.read(src.ctx, "/set/prepared/romfs.bin", sizeof combined, 0, combined, sizeof combined));
    assert(EVP_Digest(combined,sizeof combined,expected_sample,&digest_length,EVP_sha256(),NULL)==1 && digest_length==32);
    assert(!iz_external_sample(&src, &selected, true, sample) && !memcmp(sample,expected_sample,32));
    // The reference server presents the image's two physical parts as one file.
    unsigned char edge[16];
    assert(!src.read(src.ctx, "/set/prepared/romfs.bin", 1000, 492, edge, sizeof edge));
    for (unsigned i = 0; i < sizeof edge; ++i)
        assert(edge[i] == (i < 8 ? 'a' : 'b'));
    assert(src.read(src.ctx, "/set/prepared/romfs.bin", 1001, 8, edge, 1) == ESTALE);
    char path[512], second[512];
    assert(!iz_external_cache(&src, selected.folder, selected.title, argv[2], path, sizeof path));
    assert(!iz_external_cache(&src, selected.folder, selected.title, argv[2], second, sizeof second));
    assert(!strcmp(second, path));
    stop = true;
    assert(src.read(src.ctx, "/set/prepared/exefs/main", 500111, 2, edge, 1) == ECANCELED);
    stop = false;
    iz_pc_source_close(&src);
    assert(!src.ctx && !src.read && !src.list);
    assert(!iz_pc_source_open(&src, endpoint, cancel, &stop, endpoint) && !strcmp(endpoint, argv[1]));
    assert(!src.read(src.ctx, "/set/prepared/exefs/main", 500111, 2, edge, 1) && edge[0] == 2);
    iz_pc_source_close(&src);
    iz_pc_source_close(&src);
    puts(path);
}
