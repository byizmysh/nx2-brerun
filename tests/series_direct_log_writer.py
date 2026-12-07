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
static void svcSleepThread(int64_t ns) { assert(ns == 5000000); }

#include "log_queue.inc"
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
    assert(!writer_created && !written);
    quit = 0;
    writer_started = 1;
    memset(log_used, 0, sizeof log_used);
    log_claim_hint = log_producers = 0;
    log_ready = log_dropped = flushed = 0;
    log_first = log_batch_after = 0;
    log_batch_through = log_batch_drops = log_reported_drops = 0;
    log_batch_size = log_batch_sent = log_batch_synced = 0;
    log_io_unavailable = 0;
    opens = writes = syncs = closes = planned = next_write = 0;
    fail_open = fail_sync = fail_close = false;
}
static void expect_log(const char *expected, size_t size) {
    static char received[LOG_SLOT_COUNT * LOG_SLOT_BYTES + 256];
    FILE *f = fopen(path, "rb");
    assert(f && size < sizeof received);
    assert(fread(received, 1, sizeof received, f) == size);
    assert(!memcmp(received, expected, size));
    assert(!fclose(f));
}
static void expect_complete(void) {
    assert(!log_io_unavailable && !log_batch_size && flushed == log_latest() && !log_first);
    assert(!log_waits_for(log_latest()));
}
int main(int argc, char **argv) {
    assert(argc == 2);
    path = argv[1];
    reset();
    flush();
    assert(!opens);
    const u64 first = log_publish("abcdef", 6);
    assert(first && log_waits_for(first));
    planned = 2;
    write_plan[0] = 2;
    write_plan[1] = -ENOSPC;
    flush();
    assert(log_io_unavailable && !flushed && log_batch_sent == 2 && log_batch_synced == 2);
    assert(!log_waits_for(first));
    expect_log("ab", 2);
    flush();
    expect_complete();
    expect_log("abcdef", 6);
    assert(opens == 2 && writes == 3 && syncs == 2 && closes == 2);
    flush();
    assert(opens == 2);

    reset();
    assert(log_publish("xyz", 3));
    fail_open = true;
    flush();
    assert(log_io_unavailable && !log_batch_sent && !flushed && !writes && !closes);
    fail_open = false;
    planned = 2;
    write_plan[0] = 0;
    write_plan[1] = -EINTR;
    flush();
    flush();
    assert(log_io_unavailable && !log_batch_sent && !flushed && !syncs);
    expect_log("", 0);
    flush();
    expect_complete();
    expect_log("xyz", 3);

    reset();
    const u64 prior = log_publish("123456", 6);
    assert(prior);
    fail_sync = true;
    flush();
    assert(log_io_unavailable && !log_batch_synced && log_batch_sent == 6 && !flushed && writes == 1);
    expect_log("123456", 6);
    flush();
    assert(!flushed && writes == 1 && syncs == 2);
    fail_sync = false;
    fail_close = true;
    flush();
    assert(!flushed && writes == 1 && syncs == 3 && !log_batch_synced);
    fail_close = false;
    assert(log_publish("more", 4) > prior);
    flush();
    assert(writes == 1 && syncs == 4 && closes == 4);
    assert(flushed == prior);
    expect_log("123456", 6);
    flush();
    expect_complete();
    expect_log("123456more", 10);

    reset();
    static char line[LOG_SLOT_BYTES];
    static char expected[LOG_SLOT_COUNT * LOG_SLOT_BYTES + 256];
    const size_t gap_size = sizeof log_gap - 1;
    memcpy(expected, log_gap, gap_size);
    for (size_t i = 0; i < LOG_SLOT_COUNT; ++i) {
        memset(line, 'a' + i % 23, sizeof line);
        assert(log_publish(line, sizeof line));
        memcpy(expected + gap_size + i * sizeof line, line, sizeof line);
    }
    assert(!log_publish("dropped", 7) && log_dropped == 1);
    planned = 2;
    write_plan[0] = 7;
    write_plan[1] = -EIO;
    flush();
    assert(!flushed && log_batch_sent == 7 && log_batch_synced == 7 && log_io_unavailable);
    expect_log(log_gap, 7);
    planned = 3;
    write_plan[2] = 1;
    log_drain();
    expect_complete();
    expect_log(expected, gap_size + LOG_SLOT_COUNT * LOG_SLOT_BYTES);
    assert(!log_publish("closed", 6) && log_dropped == 1);
    return 0;
}
'''

with tempfile.TemporaryDirectory(prefix="brerun-log-writer-") as temp_name:
    temp = Path(temp_name)
    generated = temp / "runtime"
    sp.run(["python3", str(source / "adapt_runtime.py"), str(relink), str(generated)], check=True)
    runtime = (generated / "log.c").read_text()
    assert '#include "log_writer.inc"' in runtime
    _, _, wait_and_thread = runtime.partition("static int quit, written;")
    assert wait_and_thread
    (generated / "log_wait_check.inc").write_text(
        "static int quit, written;" + wait_and_thread.split("static int waiting;", 1)[0]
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
