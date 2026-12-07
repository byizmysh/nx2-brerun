// Exercise the actual NXN1 client over an inherited local socket.
#include "pc_reader.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static unsigned count;
static bool visit(const char *name, bool directory, uint64_t size, void *ctx) {
    (void)ctx;
    if (!strcmp(name, "world"))
        assert(directory && !size);
    else if (!strcmp(name, "romfs.bin"))
        assert(!directory && size == 300012);
    else if (!strcmp(name, "zero"))
        assert(!directory && !size);
    else
        abort();
    ++count;
    return true;
}
int main(int argc, char **argv) {
    assert(argc == 3);
    IzPcReader pc = IZ_PC_READER_INIT;
    const char *invalid[] = {"0.0.0.0",        "127.0.0.1",   "8.8.8.8",   "192.168.01.2",
                             "10.0.0.2:65536", "10.0.0.2:-1", "10.0.0.2:", "10.0.0.2:123x"};
    for (unsigned i = 0; i < sizeof invalid / sizeof *invalid; ++i)
        assert(iz_pc_connect(&pc, invalid[i]) == EINVAL && pc.fd == -1);
    pc.fd = atoi(argv[1]);
    const char *mode = argv[2];
    const char *paths[] = {"", "hello", "/..", "/foo/../x", "/a//b", "/x/", "/a:\\b", "/foo\nbar"};
    for (unsigned i = 0; i < sizeof paths / sizeof *paths; ++i)
        assert(iz_pc_list(&pc, paths[i], visit, NULL) == EINVAL);
    if (!strcmp(mode, "ok")) {
        int rc = iz_pc_list(&pc, "/", visit, NULL);
        if (rc) fprintf(stderr, "LIST failed: %s (%d)\n", strerror(rc), rc);
        assert(rc == 0 && count == 3);
        uint64_t size;
        assert(!iz_pc_open(&pc, "/romfs.bin", &size) && size == 300012);
        unsigned char *data = malloc(size);
        assert(data);
        assert(!iz_pc_read(&pc, 0, data, size));
        for (size_t i = 0; i < size; ++i)
            assert(data[i] == (i % 251));
        assert(!iz_pc_read(&pc, 41, data, 13) && data[0] == 41);
        assert(iz_pc_read(&pc, size - 1, data, 2) == EINVAL);
        assert(!iz_pc_read(&pc, size, NULL, 0));
        assert(iz_pc_open(&pc, "/absent", &size) == ENOENT && !pc.file_open);
        assert(iz_pc_read(&pc, 0, data, 1) == EBADF);
        assert(!iz_pc_open(&pc, "/zero", &size) && !size && !iz_pc_read(&pc, 0, NULL, 0));
        free(data);
    } else {
        int rc = iz_pc_list(&pc, "/", visit, NULL);
        assert(rc && !count && pc.fd == -1 && !pc.file_open);
        if (!strcmp(mode, "timeout")) assert(rc == ETIMEDOUT);
        if (!strcmp(mode, "long")) assert(rc == EFBIG);
        if (!strcmp(mode, "bad")) assert(rc == EPROTO);
        if (!strcmp(mode, "size")) assert(rc == EOVERFLOW);
    }
    iz_pc_close(&pc);
    iz_pc_close(&pc);
}
