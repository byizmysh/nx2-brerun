"""Exercise the direct runtime log queue under controlled and concurrent schedules."""
from pathlib import Path
import os
import subprocess as sp
import tempfile

repo = Path(__file__).resolve().parents[1]
source = repo / "src/runtime-upstream/log_queue.inc"
code = source.read_text()
marker = "u64 head = __atomic_load_n(&log_ready, __ATOMIC_RELAXED);"
assert code.count(marker) == 1, "queue publication anchor changed"
code = code.replace(marker, "log_test_before_publish();\n    " + marker)

HOST = r'''
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
typedef uint64_t u64;

static _Thread_local bool pause_before_publish;
static int pause_seen, resume_paused;
static void log_test_before_publish(void) {
    if (!pause_before_publish) return;
    __atomic_store_n(&pause_seen, 1, __ATOMIC_RELEASE);
    while (!__atomic_load_n(&resume_paused, __ATOMIC_ACQUIRE)) sched_yield();
}
#include "log_queue_test.inc"

static u64 drop_count(void) {
    return __atomic_load_n(&log_dropped, __ATOMIC_ACQUIRE);
}
static unsigned drain(const char *expect, size_t expect_size, u64 *last) {
    unsigned first = log_detach(), count = 0;
    while (first) {
        assert(first <= LOG_SLOT_COUNT);
        unsigned id = first;
        first = log_slots[id - 1].next;
        assert(log_slots[id - 1].ordinal > *last);
        *last = log_slots[id - 1].ordinal;
        assert(log_slots[id - 1].size <= 510);
        if (expect) {
            assert(log_slots[id - 1].size == expect_size);
            assert(!memcmp(log_slots[id - 1].bytes, expect, expect_size));
        }
        log_release(id);
        ++count;
    }
    return count;
}
static void *paused(void *arg) {
    u64 *result = arg;
    pause_before_publish = true;
    *result = log_publish("PAUSED", 6);
    return NULL;
}

enum { WORKERS = 4, PER_WORKER = 800 };
static u64 returned[WORKERS][PER_WORKER];
static u64 seen[WORKERS][PER_WORKER];
static int finished;
static void *producer(void *arg) {
    unsigned worker = (unsigned)(uintptr_t)arg;
    for (unsigned i = 0; i < PER_WORKER; ++i) {
        char line[32];
        int n = snprintf(line, sizeof line, "%u:%u", worker, i);
        assert(n > 0 && n < (int)sizeof line);
        returned[worker][i] = log_publish(line, (size_t)n);
    }
    __atomic_fetch_add(&finished, 1, __ATOMIC_RELEASE);
    return NULL;
}
static unsigned drain_stress(u64 *last) {
    unsigned first = log_detach(), count = 0;
    while (first) {
        assert(first <= LOG_SLOT_COUNT);
        unsigned id = first;
        first = log_slots[id - 1].next;
        assert(log_slots[id - 1].ordinal > *last);
        *last = log_slots[id - 1].ordinal;
        char line[32];
        size_t n = log_slots[id - 1].size;
        assert(n > 0 && n < sizeof line);
        memcpy(line, log_slots[id - 1].bytes, n);
        line[n] = 0;
        unsigned worker, index;
        assert(sscanf(line, "%u:%u", &worker, &index) == 2);
        assert(worker < WORKERS && index < PER_WORKER);
        assert(!seen[worker][index]);
        seen[worker][index] = *last;
        log_release(id);
        ++count;
    }
    return count;
}

int main(void) {
    u64 last = 0;
    u64 a = log_publish("A", 1), b = log_publish("B", 1);
    assert(a && b && a < b && log_latest() >= b);
    unsigned first = log_detach();
    assert(first && !memcmp(log_slots[first - 1].bytes, "A", 1));
    unsigned second = log_slots[first - 1].next;
    assert(second && !memcmp(log_slots[second - 1].bytes, "B", 1));
    assert(!log_slots[second - 1].next);
    last = log_slots[second - 1].ordinal;
    log_release(first);
    log_release(second);

    for (unsigned i = 0; i < LOG_SLOT_COUNT * 2; ++i) {
        assert(log_publish("R", 1));
        assert(drain("R", 1, &last) == 1);
    }

    u64 dropped_before = drop_count();
    for (unsigned i = 0; i < LOG_SLOT_COUNT; ++i) assert(log_publish("F", 1));
    assert(log_publish("OVERFLOW", 8) == 0);
    assert(drop_count() == dropped_before + 1);
    assert(drain("F", 1, &last) == LOG_SLOT_COUNT);
    assert(log_publish("REUSED", 6));
    assert(drain("REUSED", 6, &last) == 1);

    pthread_t paused_thread;
    u64 paused_ordinal = 0;
    assert(!pthread_create(&paused_thread, NULL, paused, &paused_ordinal));
    time_t deadline = time(NULL) + 5;
    while (!__atomic_load_n(&pause_seen, __ATOMIC_ACQUIRE) && time(NULL) < deadline) sched_yield();
    assert(__atomic_load_n(&pause_seen, __ATOMIC_ACQUIRE));
    u64 other_ordinal = log_publish("OTHER", 5);
    assert(other_ordinal);
    assert(drain("OTHER", 5, &last) == 1); // No head-of-line stall.
    __atomic_store_n(&resume_paused, 1, __ATOMIC_RELEASE);
    assert(!pthread_join(paused_thread, NULL));
    assert(paused_ordinal > other_ordinal);
    assert(drain("PAUSED", 6, &last) == 1);

    dropped_before = drop_count();
    pthread_t workers[WORKERS];
    for (unsigned w = 0; w < WORKERS; ++w)
        assert(!pthread_create(&workers[w], NULL, producer, (void *)(uintptr_t)w));
    while (__atomic_load_n(&finished, __ATOMIC_ACQUIRE) != WORKERS) {
        if (!drain_stress(&last)) sched_yield();
    }
    for (unsigned w = 0; w < WORKERS; ++w) assert(!pthread_join(workers[w], NULL));
    while (drain_stress(&last)) {}
    unsigned drops = 0;
    for (unsigned w = 0; w < WORKERS; ++w)
        for (unsigned i = 0; i < PER_WORKER; ++i) {
            if (returned[w][i]) assert(seen[w][i] == returned[w][i]);
            else { assert(!seen[w][i]); ++drops; }
        }
    assert(drop_count() - dropped_before == drops);

    __atomic_store_n(&pause_seen, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&resume_paused, 0, __ATOMIC_RELAXED);
    assert(!pthread_create(&paused_thread, NULL, paused, &paused_ordinal));
    deadline = time(NULL) + 5;
    while (!__atomic_load_n(&pause_seen, __ATOMIC_ACQUIRE) && time(NULL) < deadline) sched_yield();
    assert(__atomic_load_n(&pause_seen, __ATOMIC_ACQUIRE));
    assert(__atomic_fetch_or(&log_producers, log_closed_bit, __ATOMIC_ACQ_REL) == 1);
    assert(!log_publish("CLOSED", 6));
    __atomic_store_n(&resume_paused, 1, __ATOMIC_RELEASE);
    assert(!pthread_join(paused_thread, NULL));
    assert(__atomic_load_n(&log_producers, __ATOMIC_ACQUIRE) == log_closed_bit);
    assert(drain("PAUSED", 6, &last) == 1);
    printf("direct log queue: full/drop/reuse, stalled producer, concurrent order and shutdown passed (%u stress drops)\n",
           drops);
}
'''

with tempfile.TemporaryDirectory(prefix="brerun-log-queue-") as temp_name:
    temp = Path(temp_name)
    (temp / "log_queue_test.inc").write_text(code)
    (temp / "queue.c").write_text(HOST)
    for sanitizer in ("thread", "address,undefined"):
        binary = temp / ("queue-" + sanitizer.replace(",", "-"))
        sp.run(["cc", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                "-pthread", "-fsanitize=" + sanitizer, "-no-pie", "-I", temp,
                temp / "queue.c", "-o", binary], check=True)
        env = {**os.environ, "TSAN_OPTIONS": "halt_on_error=1", "ASAN_OPTIONS": "detect_leaks=0",
               "UBSAN_OPTIONS": "halt_on_error=1"}
        sp.run([binary], check=True, env=env, timeout=30)
