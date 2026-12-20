"""Check that generated writer-origin logging never waits on its own flush."""
from pathlib import Path
import os
import subprocess as sp
import tempfile

source = Path(__file__).resolve().parents[1]
relink = Path(os.environ.get("NX2_RELINK_SOURCE", Path.home() / ".local/opt/nx2-relink-0.1.12"))

with tempfile.TemporaryDirectory(prefix="brerun-log-writer-wait-") as temp_name:
    temp = Path(temp_name)
    runtime = temp / "runtime"
    sp.run(["python3", source / "adapt_runtime.py", relink, runtime], check=True)
    log = (runtime / "log.c").read_text()
    assert "nx2_log_wait(nx2_debug != 0);" in (runtime / "loader.c").read_text()
    begin = log.index('#include "log_queue.inc"')
    end = log.index('#include "log_writer.inc"', begin)
    settle_begin = log.index("void nx2_log_settle(void)")
    settle_end = log.index("\n}", settle_begin) + 2
    mode_begin = log.index("static void mode_said(void)")
    mode_end = log.index("#endif", mode_begin)
    production = log[begin:end] + log[settle_begin:settle_end] + "\n" + log[mode_begin:mode_end]
    test = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#define __SWITCH2__ 1
#define R_FAILED(result) ((result) != 0)
#define R_SUCCEEDED(result) (!(result))
typedef uint64_t u64;
typedef int64_t s64;
typedef uint32_t u32;
typedef uint16_t u16;
typedef uint8_t u8;
typedef int Thread;
typedef enum {
    ApmPerformanceMode_Normal, ApmPerformanceMode_Boost, ApmPerformanceMode_Invalid
} ApmPerformanceMode;
static ApmPerformanceMode test_mode;
static unsigned sleeps, debug_calls;
static _Alignas(u16) unsigned char tls[0x200];
static void *armGetTls(void) { return tls; }
static void svcOutputDebugString(const char *text, u64 size) {
    assert(text && size); ++debug_calls;
}
static void svcSleepThread(int64_t ns) { assert(ns == 500000); ++sleeps; }
static int apmInitialize(void) { return 0; }
static int apmGetPerformanceMode(ApmPerformanceMode *mode) { *mode = test_mode; return 0; }
static int appletGetCurrentPerformanceConfiguration(u32 *config) { *config = 2; return 0; }
static int apmGetPerformanceConfiguration(ApmPerformanceMode mode, u32 *config) {
    *config = (u32)mode + 1;
    return 0;
}
''' + production + r'''
int main(void) {
    assert(writer == 0 && !writer_created && !written);
    __atomic_store_n(&writer_started, 1, __ATOMIC_RELEASE);
    nx2_log_wait(1);
    nx2_log("game %u", (u64)7);
    assert(sleeps == 1000 && debug_calls == 1);
    sleeps = 0;
    mode_said();
    assert(sleeps == 0 && debug_calls == 2);
    mode_said();
    assert(sleeps == 0 && debug_calls == 2);
    test_mode = ApmPerformanceMode_Boost;
    mode_said();
    assert(sleeps == 0 && debug_calls == 3);
    tls[0x100] = 1; // A game SDK section where no system calls may be made.
    nx2_log("tls");
    assert(sleeps == 0 && debug_calls == 3);
    const unsigned first = log_detach();
    assert(first && !memcmp(log_slots[first - 1].bytes, "game 7", 6));
    const unsigned handheld = log_slots[first - 1].next;
    const char handheld_log[] = "[nx2] the console is handheld";
    assert(handheld && !memcmp(log_slots[handheld - 1].bytes, handheld_log, sizeof handheld_log - 1));
    const unsigned docked = log_slots[handheld - 1].next;
    const char docked_log[] = "[nx2] the console is docked";
    assert(docked && !memcmp(log_slots[docked - 1].bytes, docked_log, sizeof docked_log - 1));
    const unsigned held = log_slots[docked - 1].next;
    assert(held && !memcmp(log_slots[held - 1].bytes, "tls", 3) && !log_slots[held - 1].next);
    assert(log_latest() == log_slots[held - 1].ordinal);
    tls[0x100] = 0;
    nx2_log_wait(0);
    nx2_log("normal");
    assert(sleeps == 0 && debug_calls == 4);
    nx2_log_wait(1);
    __atomic_store_n(&writer_started, 0, __ATOMIC_RELEASE);
    nx2_log("no worker");
    nx2_log_settle();
    assert(sleeps == 0 && debug_calls == 5);
    __atomic_store_n(&writer_started, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&quit, 1, __ATOMIC_RELEASE);
    nx2_log("worker stopping");
    nx2_log_settle();
    assert(sleeps == 0 && debug_calls == 6);
    puts("writer logging skips self-wait; normal writes queue immediately, debug retains 500 ms cap and TLS guard");
}
'''
    (temp / "test.c").write_text(test)
    binary = temp / "test"
    sp.run(["cc", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
            "-fsanitize=address,undefined", "-no-pie", "-I", runtime, temp / "test.c", "-o", binary],
           check=True)
    sp.run([binary], check=True, env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0",
                                      "UBSAN_OPTIONS": "halt_on_error=1"})
