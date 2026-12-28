// Exercise the actual NXN1 client over an inherited local socket.
#include "pc_reader.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <poll.h>
static unsigned count;
static bool visit(const char *name, bool directory, uint64_t size, void *ctx) {
    (void)ctx;
    if (!strcmp(name, "world"))
        assert(directory && !size);
    else if (!strcmp(name, "romfs.bin"))
        assert(!directory && size == 300012);
    else if (!strncmp(name, "entry-", 6))
        assert(!directory && size == 1);
    else if (!strcmp(name, "zero"))
        assert(!directory && !size);
    else
        abort();
    ++count;
    return true;
}
// Arm Back after one idle poll. A stalled peer must yield to the worker before
// the full network deadline. No sleeps or test-only time source are required.
static unsigned idle_polls, readable_polls, cancel_after_reads;
static bool checking_cancel;
static bool user_back(void *ctx) { return *(unsigned *)ctx != 0; }
int __real_poll(struct pollfd *, nfds_t, int);
int __wrap_poll(struct pollfd *fds, nfds_t n, int wait_ms) {
    if (checking_cancel) assert(wait_ms > 0 && wait_ms <= 50);
    int rc = __real_poll(fds, n, wait_ms);
    if (checking_cancel && rc > 0 && (fds[0].revents & POLLIN)) ++readable_polls;
    if (checking_cancel && !rc && readable_polls >= cancel_after_reads) ++idle_polls;
    return rc;
}
int main(int argc, char **argv) {
    assert(argc == 3 || argc == 4);
    IzPcReader pc = IZ_PC_READER_INIT;
    const char *invalid[] = {"0.0.0.0",        "127.0.0.1",   "8.8.8.8",   "192.168.01.2",
                             "10.0.0.2:65536", "10.0.0.2:-1", "10.0.0.2:", "10.0.0.2:123x"};
    for (unsigned i = 0; i < sizeof invalid / sizeof *invalid; ++i)
        assert(iz_pc_connect(&pc, invalid[i]) == EINVAL && pc.fd == -1);
    char address[IZ_PC_HOST_CAP]="192.168.1.2";
    assert(!iz_pc_endpoint(address,address) && !strcmp(address,"192.168.1.2:28380"));
    assert(!iz_pc_endpoint("10.42.0.1:54321",address) && !strcmp(address,"10.42.0.1:54321"));
    pc.fd = atoi(argv[1]);
    const char *mode = argv[2];
    if (!strcmp(mode, "cancel") || !strcmp(mode, "cancel-body")) {
        cancel_after_reads = !strcmp(mode, "cancel-body") ? 2 : 0;
        pc.cancel = user_back;
        pc.user = &idle_polls;
        checking_cancel = true;
    }
    const char *paths[] = {"", "hello", "/..", "/foo/../x", "/a//b", "/x/", "/a:\\b", "/foo\nbar"};
    for (unsigned i = 0; i < sizeof paths / sizeof *paths; ++i)
        assert(iz_pc_list(&pc, paths[i], visit, NULL) == EINVAL);
    if (!strcmp(mode, "ok") || !strcmp(mode, "progress")) {
        int rc = iz_pc_list(&pc, "/", visit, NULL);
        if (rc) fprintf(stderr, "LIST failed: %s (%d)\n", strerror(rc), rc);
        assert(rc == 0 && count == (!strcmp(mode, "progress") ? 1027u : 3u));
        uint64_t size;
        assert(!iz_pc_open(&pc, "/romfs.bin", &size) && size == 300012);
        unsigned char *data = malloc(size);
        assert(data);
        assert(!iz_pc_read(&pc, 0, data, size));
        if (!strcmp(mode,"progress")) {
            assert(pc.window==128*1024);
            for (int i=0;i<4;i++) assert(!iz_pc_read(&pc,0,data,128*1024));
            assert(pc.window==256*1024);
        }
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
        if (checking_cancel) assert(rc == ECANCELED && idle_polls == 1);
        if (!strcmp(mode, "timeout") || !strcmp(mode, "stall-body") || !strcmp(mode, "limit"))
            assert(rc == ETIMEDOUT);
        if (!strcmp(mode, "long")) assert(rc == EFBIG);
        if (!strcmp(mode, "bad")) assert(rc == EPROTO);
        if (!strcmp(mode, "size")) assert(rc == EOVERFLOW);
    }
    if (argc == 4) {
        // Retry on a fresh TCP connection using the same reader after an error.
        assert(pc.fd == -1 && !pc.file_open);
        pc.cancel = NULL;
        checking_cancel = false;
        pc.fd = atoi(argv[3]);
        uint64_t bytes;
        unsigned char value;
        assert(!iz_pc_list(&pc, "/", visit, NULL) && count == 3);
        assert(!iz_pc_open(&pc, "/romfs.bin", &bytes) && bytes == 300012);
        assert(!iz_pc_read(&pc, 17, &value, 1) && value == 17);
    }
    iz_pc_close(&pc);
    iz_pc_close(&pc);
}
