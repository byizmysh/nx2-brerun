"""Exercise the generated runtime writer with short writes and card I/O faults."""
from pathlib import Path
import os
import subprocess as sp
import tempfile

source = Path(__file__).resolve().parents[1]
relink = Path(os.environ.get("NX2_RELINK_SOURCE", Path.home() / ".local/opt/nx2-relink-0.1.12"))

HOST = r'''
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

typedef uint64_t u64;
typedef int Mutex;
static void mutexLock(Mutex *mutex) { assert(!(*mutex)++); }
static void mutexUnlock(Mutex *mutex) { assert((*mutex)-- == 1); }

#define RING (1u << 18)
static char ring[RING];
static u64 ring_in, ring_out;
static const char *path;
static unsigned opens, writes, syncs, closes;
static bool fail_open, fail_sync, fail_close;
static ssize_t write_plan[3];
static unsigned planned, next_write;

#define NX2_F(name) (assert(!strcmp(name, "log.txt")), path)
static int checked_open(const char *file, int flags, mode_t mode) {
    ++opens;
    assert((flags & (O_APPEND | O_CREAT | O_ACCMODE)) == (O_APPEND | O_CREAT | O_WRONLY));
    if (fail_open) { errno = EIO; return -1; }
    return open(file, flags, mode);
}
static ssize_t checked_write(int fd, const void *bytes, size_t count) {
    ++writes;
    if (next_write < planned) {
        ssize_t action = write_plan[next_write++];
        if (action < 0) { errno = (int)-action; return -1; }
        if (!action) return 0;
        if ((size_t)action < count) count = (size_t)action;
    }
    return write(fd, bytes, count);
}
static int checked_sync(int fd) {
    ++syncs;
    if (fail_sync) { errno = EIO; return -1; }
    return fsync(fd);
}
static int checked_close(int fd) {
    ++closes;
    int result = close(fd);
    if (fail_close) { errno = EIO; return -1; }
    return result;
}

#include "log_wait_check.inc"
#define open checked_open
#define write checked_write
#define fsync checked_sync
#define close checked_close
#include "log_writer.inc"
#undef open
#undef write
#undef fsync
#undef close

static void reset(void) {
    if (unlink(path)) assert(errno == ENOENT);
    memset(ring, 0, sizeof ring);
    ring_in = ring_out = flushed = log_written_through = 0;
    log_io_unavailable = log_sync_pending = 0;
    log_gap_offset = sizeof log_gap - 1;
    opens = writes = syncs = closes = planned = next_write = 0;
    fail_open = fail_sync = fail_close = false;
}
static void append(const char *text, size_t size) {
    for (size_t i = 0; i < size; ++i) ring[(ring_in + i) & (RING - 1)] = text[i];
    ring_in += size;
}
static void expect_log(const char *expected, size_t size) {
    static char received[RING + 256];
    FILE *f = fopen(path, "rb");
    assert(f && size < sizeof received);
    assert(fread(received, 1, sizeof received, f) == size);
    assert(!memcmp(received, expected, size));
    assert(!fclose(f));
}
static void expect_complete(void) {
    assert(!log_io_unavailable && !log_sync_pending && flushed == ring_in && ring_out == ring_in);
    assert(!log_waits_for(ring_in));
}
int main(int argc, char **argv) {
    assert(argc == 2);
    path = argv[1];
    reset();
    flush();
    assert(!opens);
    append("abcdef", 6);
    assert(log_waits_for(6));
    planned = 2;
    write_plan[0] = 2;
    write_plan[1] = -ENOSPC;
    flush();
    assert(log_io_unavailable && flushed == 2 && ring_out == 2 && !log_sync_pending);
    assert(!log_waits_for(6));
    expect_log("ab", 2);
    flush();
    expect_complete();
    expect_log("abcdef", 6);
    assert(opens == 2 && writes == 3 && syncs == 2 && closes == 2);
    flush();
    assert(opens == 2);

    reset();
    append("xyz", 3);
    fail_open = true;
    flush();
    assert(log_io_unavailable && !ring_out && !flushed && !writes && !closes);
    fail_open = false;
    planned = 2;
    write_plan[0] = 0;
    write_plan[1] = -EINTR;
    flush();
    flush();
    assert(log_io_unavailable && !ring_out && !flushed && !syncs);
    expect_log("", 0);
    flush();
    expect_complete();
    expect_log("xyz", 3);

    reset();
    append("123456", 6);
    fail_sync = true;
    flush();
    assert(log_io_unavailable && log_sync_pending && ring_out == 6 && !flushed && writes == 1);
    expect_log("123456", 6);
    flush();
    assert(!flushed && writes == 1 && syncs == 2);
    fail_sync = false;
    fail_close = true;
    flush();
    assert(!flushed && writes == 1 && syncs == 3 && log_sync_pending);
    fail_close = false;
    flush();
    assert(writes == 1 && syncs == 4 && closes == 4);
    expect_complete();
    expect_log("123456", 6);

    reset();
    static char overflow[RING + 3];
    static char expected[RING + 256];
    const size_t gap_size = sizeof log_gap - 1;
    for (size_t i = 0; i < sizeof overflow; ++i) overflow[i] = 'a' + i % 23;
    append(overflow, sizeof overflow);
    planned = 2;
    write_plan[0] = 7;
    write_plan[1] = -EIO;
    flush();
    assert(flushed == 0 && ring_out == 3 && log_gap_offset == 7 && log_io_unavailable);
    expect_log(log_gap, 7);
    planned = 3;
    write_plan[2] = 1;
    flush();
    expect_complete();
    memcpy(expected, log_gap, gap_size);
    memcpy(expected + gap_size, overflow + 3, RING);
    expect_log(expected, gap_size + RING);
    return 0;
}
'''

with tempfile.TemporaryDirectory(prefix="brerun-log-writer-") as temp_name:
    temp = Path(temp_name)
    generated = temp / "runtime"
    sp.run(["python3", str(source / "adapt_runtime.py"), str(relink), str(generated)], check=True)
    runtime = (generated / "log.c").read_text()
    assert '#include "log_writer.inc"' in runtime
    _, _, wait_and_thread = runtime.partition("static u64 flushed;")
    (generated / "log_wait_check.inc").write_text(
        "static u64 flushed;" + wait_and_thread.split("static volatile int waiting;", 1)[0]
    )
    assert runtime.count("log_waits_for(") == 3
    assert runtime.index("+ 0x100)) return;") < runtime.index("svcOutputDebugString(line, (u64)n);")
    test = temp / "writer.c"
    test.write_text(HOST)
    exe = temp / "writer"
    sp.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
            "-no-pie", "-I", str(generated), str(test), "-o", str(exe)], check=True)
    for layout in ("iz2s/modules/nx2-brerun", "switch/nx2-brerun"):
        folder = temp / layout
        folder.mkdir(parents=True)
        sp.run([str(exe), str(folder / "log.txt")], check=True,
               env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0", "UBSAN_OPTIONS": "halt_on_error=1"})
print("Both direct-log paths passed short, zero and interrupted writes, open/sync/close errors, and buffer overflow.")
