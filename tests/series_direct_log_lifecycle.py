"""Exercise the generated runtime's shutdown against a fake kernel thread handle."""
from pathlib import Path
import os
import subprocess as sp
import tempfile

source = Path(__file__).resolve().parents[1]
relink = Path(os.environ.get("NX2_RELINK_SOURCE", Path.home() / ".local/opt/nx2-relink-0.1.12"))

with tempfile.TemporaryDirectory(prefix="brerun-log-lifecycle-") as temp_name:
    temp = Path(temp_name)
    runtime = temp / "runtime"
    sp.run(["python3", source / "adapt_runtime.py", relink, runtime], check=True)
    log = (runtime / "log.c").read_text()

    def section(begin, end):
        start = log.index(begin)
        return log[start:log.index(end, start)]

    test = r'''
#include <assert.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define NX2_F(name) name
#define R_SUCCEEDED(result) (!(result))
#define R_FAILED(result) ((result) != 0)
typedef uint64_t u64;
typedef unsigned Handle;
typedef struct { Handle handle; } Thread;
typedef struct { long long began; unsigned long long token; } CrashRun;

enum Scenario {
    NORMAL, LOAD_FAIL, CRASH_NOW, REPORT_FAIL, TIMEOUT, CREATE_FAIL, START_FAIL,
    START_CLOSE_FAIL, CLOSE_FAIL, GAME_WAIT, GAME_ACK, GAME_NO_WORKER
};
static enum Scenario scenario;
static jmp_buf process_ended;
static bool created, started, worker_exited;
static unsigned joins, closes, drains, removals, reports, sleeps;
static void (*worker_entry)(void *);

static u64 log_producers;
static const u64 log_closed_bit = 1;
static volatile int closing, crash_now;
static const char *volatile crash_why;
static const CrashRun active_crash_run = {5, 6};
''' + section("static int quit, written;", "static void put(") + r'''

static int threadCreate(Thread *thread, void (*entry)(void *), void *arg,
                        void *stack, size_t size, int priority, int core) {
    assert(thread == &writer && entry && !arg && !stack && size && priority && core);
    if (scenario == CREATE_FAIL || scenario == GAME_NO_WORKER) return 1;
    thread->handle = 3;
    worker_entry = entry;
    created = true;
    return 0;
}

static int threadStart(Thread *thread) {
    assert(created && thread == &writer && worker_entry);
    if (scenario == START_FAIL || scenario == START_CLOSE_FAIL) return 1;
    started = true;
    return 0;
}

static int threadClose(Thread *thread) {
    assert(created && thread == &writer);
    assert(!started || (worker_exited && joins == 1));
    ++closes;
    if (scenario == CLOSE_FAIL || (scenario == START_CLOSE_FAIL && closes == 1)) return 1;
    created = false;
    return 0;
}

static int waitSingleHandle(Handle handle, u64 timeout) {
    assert(created && started && handle == writer.handle);
    assert(!worker_exited && !closes && quit && timeout == 2000000000ull);
    ++joins;
    if (scenario == TIMEOUT) return 1;
    worker_entry(NULL);
    worker_exited = true;
    return 0;
}

static void svcSleepThread(u64 ns) {
    if (ns == 20000000) {
        assert(scenario == GAME_WAIT || scenario == GAME_ACK);
        ++sleeps;
        if (scenario == GAME_ACK) __atomic_store_n(&written, 1, __ATOMIC_RELEASE);
    } else {
        assert((ns == 500000 || ns == 50000000) && started && joins == 1);
    }
}

static void svcExitProcess(void) { longjmp(process_ended, 1); }
static unsigned view_attempts, view_warnings;
int iz_ips_flush(void) { assert(!crash_now); return 0; }
int iz_overlay_flush(void) {
    assert(!crash_now);
    ++view_attempts;
    return scenario == NORMAL ? -1 : 0;
}
static void log_from_writer(const char *msg, ...) {
    assert(view_attempts && strstr(msg, "Could not save the selected view"));
    ++view_warnings;
}
static void log_drain(void) { ++drains; }
static void flush(void) { assert(false); }

static int remove_marker(const char *path) {
    assert(!strcmp(path, "running"));
    ++removals;
    return 0;
}

static bool crash_file(const char *why, const char *detail, const char *path, CrashRun run) {
    assert(why == crash_why && !detail && !strcmp(path, "log.txt"));
    assert(run.began == 5 && run.token == 6 && drains == 1);
    ++reports;
    return scenario != REPORT_FAIL;
}

#define remove remove_marker
''' + section("static void log_finish_run(", '#include "log_rotation.inc"') + log[
        log.index("static _Noreturn void log_exit_process("):
    ] + r'''

int main(void) {
    for (scenario = NORMAL; scenario <= GAME_NO_WORKER; ++scenario) {
        quit = written = waiting = writer_started = log_io_unavailable = crash_now = 0;
        writer_created = created = started = worker_exited = false;
        joins = closes = drains = removals = reports = sleeps = 0;
        crash_why = scenario == NORMAL || scenario == CLOSE_FAIL ? NULL : "load failed";
        crash_now = scenario == CRASH_NOW || scenario == REPORT_FAIL;

        view_attempts = view_warnings = 0;
        log_start_writer();
        assert(log_has_writer() == started && writer_created == created);
        assert(log_waits_for(1) == started && log_io_unavailable == !started);

        if (scenario >= GAME_WAIT) {
            if (!setjmp(process_ended)) {
                nx2_exit();
                assert(false);
            }
            assert(quit && !joins && !closes && !drains && !reports && !removals);
            const unsigned expected_sleeps = scenario == GAME_WAIT ? 100 : scenario == GAME_ACK ? 1 : 0;
            assert(sleeps == expected_sleeps);
            continue;
        }

        if (scenario == TIMEOUT || scenario == CLOSE_FAIL) {
            if (scenario == TIMEOUT) {
                // Software completion alone is insufficient to release runtime resources.
                __atomic_store_n(&written, 1, __ATOMIC_RELEASE);
            }
            if (!setjmp(process_ended)) {
                nx2_log_end();
                assert(false);
            }
            assert(quit && !log_waits_for(1) && joins == 1 && created);
            assert((closes == 1) == worker_exited);
            assert((drains == 1) == worker_exited);
            assert(worker_exited == (scenario == CLOSE_FAIL));
            continue;
        }

        nx2_log_end();
        assert(quit && !log_waits_for(1) && drains == 1 && removals > 0);
        assert((joins == 1) == started && worker_exited == started && written == started);
        assert(!writer_created && !created && !log_has_writer());
        assert(reports == (unsigned)(scenario != NORMAL));
        if (scenario == NORMAL) assert(view_attempts == 1 && view_warnings == 1);
        if (scenario == CRASH_NOW || scenario == REPORT_FAIL) assert(!view_attempts && !view_warnings);
        const unsigned expected_closes = scenario == CREATE_FAIL ? 0 : scenario == START_CLOSE_FAIL ? 2 : 1;
        assert(closes == expected_closes);
    }
    puts("worker joins, bounded exits, fallback drains and crash de-duplication passed");
}
'''
    harness = temp / "test.c"
    harness.write_text(test)
    binary = temp / "test"
    sp.run(["cc", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
            "-fsanitize=address,undefined", "-no-pie", harness, "-o", binary], check=True)
    sp.run([binary], check=True, env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0",
                                      "UBSAN_OPTIONS": "halt_on_error=1"})

with tempfile.TemporaryDirectory(prefix='brerun-single-run-') as case:
    once = Path(case) / 'once'
    sp.run(['cc','-std=gnu17','-Wall','-Werror','-Isrc','-fsanitize=address,undefined',
            '-no-pie','tests/direct_detail.c','-o',once],cwd=source,check=True)
    sp.run([once],cwd=case,check=True)
    print('PASS startup detail: single use, unavailable memory counters, folder, link and invalid marker')
