#include "memory_learning.h"
#include "settings.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

void nx2_log(const char *fmt, ...);

/* Only the existing loader watcher writes the SD. Guest callbacks record events atomically. */
static atomic_bool active, visible, refused;
static atomic_uint reported, frames;
static char nro[704];
static uint64_t game;
static IzLearnedMemory saved;
static unsigned running, repeats, last_look;
static uint64_t last_offset;
static bool tried, failed;

// Only failed MapPhysicalMemory calls reach this counter. Successful mappings,
// unmaps, heap sizing and graphics pool allocation are separate operations.
static _Atomic uint64_t map_limits, map_ooms, map_other, largest_refusal;
// A window runs from the first refusal through the next successful map
// anywhere in the process. It need not be a retry of the same address.
// Encode the start as us + 1 to keep zero as the idle state.
static _Atomic uint64_t map_since, resumed, longest_us, first_us, first_bytes;
static uint64_t last_count, last_sample, last_resumed;

bool iz_map_allows_trim(void) {
    return !atomic_load_explicit(&map_ooms, memory_order_acquire) &&
           !atomic_load_explicit(&map_other, memory_order_acquire);
}

bool iz_map_pending(void) {
    return atomic_load_explicit(&map_since, memory_order_relaxed) != 0;
}

static void raise_peak(_Atomic uint64_t *peak, uint64_t value) {
    uint64_t old = atomic_load_explicit(peak, memory_order_relaxed);
    while (old < value && !atomic_compare_exchange_weak_explicit(
               peak, &old, value, memory_order_relaxed, memory_order_relaxed)) {}
}

void iz_map_refusal(uint32_t result, uint64_t bytes) {
    if (!result) return;
    raise_peak(&largest_refusal, bytes);
    // A resource limit can be recoverable. Only a confirmed OutOfMemory
    // takes the existing hard-failure path for opt-in heap learning.
    if (result == IZ_MAP_MEMORY) {
        atomic_fetch_add_explicit(&map_ooms, 1, memory_order_release);
        iz_learn_physical_refusal();
    } else if (result == IZ_MAP_LIMIT) {
        atomic_fetch_add_explicit(&map_limits, 1, memory_order_release);
    } else atomic_fetch_add_explicit(&map_other, 1, memory_order_release);
}

void iz_map_result(uint32_t result, uint64_t bytes, uint64_t us) {
    uint64_t since = 0;
    if (result) {
        atomic_compare_exchange_strong_explicit(&map_since, &since, us + 1,
                                                memory_order_relaxed, memory_order_relaxed);
        iz_map_refusal(result, bytes);
        return;
    }
    // A delayed callback must not close a newer window on a different thread.
    since = atomic_load_explicit(&map_since, memory_order_relaxed);
    if (!since || us < since - 1 ||
        !atomic_compare_exchange_strong_explicit(&map_since, &since, 0,
                                                memory_order_relaxed, memory_order_relaxed)) return;
    const uint64_t duration = us - (since - 1);
    raise_peak(&longest_us, duration);
    uint64_t none = 0;
    if (atomic_compare_exchange_strong_explicit(&first_bytes, &none, bytes,
                                                memory_order_relaxed, memory_order_relaxed))
        atomic_store_explicit(&first_us, duration, memory_order_relaxed);
    atomic_fetch_add_explicit(&resumed, 1, memory_order_release);
}

// Existing log worker only. Keep the sparse per-call traces, but do not infer
// totals from them. If HOME kills the process the last sample is a lower bound.
size_t iz_map_sample(char *out, size_t cap, uint64_t ms, int terminal) {
    const uint64_t limits = atomic_load_explicit(&map_limits, memory_order_acquire);
    const uint64_t ooms = atomic_load_explicit(&map_ooms, memory_order_acquire);
    const uint64_t other = atomic_load_explicit(&map_other, memory_order_acquire);
    const uint64_t n = limits + ooms + other;
    const uint64_t done = atomic_load_explicit(&resumed, memory_order_acquire);
    const uint64_t since = atomic_load_explicit(&map_since, memory_order_relaxed);
    if (!n || !out || !cap || (n == last_count && done == last_resumed && !(terminal && since))) return 0;
    if (!terminal && last_count && ms >= last_sample && ms - last_sample < 5000) return 0;
    const uint64_t peak = atomic_load_explicit(&largest_refusal, memory_order_relaxed);
    int len = snprintf(out, cap,
        "[memory] MapPhysicalMemory: %llu calls refused including retries; limit=%llu oom=%llu other=%llu; largest %llu KiB\n",
        (unsigned long long)n, (unsigned long long)limits, (unsigned long long)ooms,
        (unsigned long long)other, (unsigned long long)(peak >> 10));
    if (len <= 0 || (size_t)len >= cap) return 0;
    if (done || since) {
        const uint64_t began_ms = since ? (since - 1) / 1000 : ms;
        const int more = snprintf(out + len - 1, cap - len + 1,
            "; resumed=%llu first=%llu KiB after %llu us longest=%llu us pending=%u age=%llu ms\n",
            (unsigned long long)done,
            (unsigned long long)(atomic_load_explicit(&first_bytes, memory_order_relaxed) >> 10),
            (unsigned long long)atomic_load_explicit(&first_us, memory_order_relaxed),
            (unsigned long long)atomic_load_explicit(&longest_us, memory_order_relaxed),
            (unsigned)!!since, (unsigned long long)(ms > began_ms ? ms - began_ms : 0));
        if (more <= 0 || (size_t)more >= cap - len + 1) return 0;
        len += more - 1;
    }
    last_resumed = done;
    last_count = n;
    last_sample = ms;
    return (size_t)len;
}

bool iz_learn_stop(void) {
    return atomic_exchange_explicit(&active, false, memory_order_acq_rel);
}

unsigned iz_learn_begin(const char *self, uint64_t title) {
    iz_learn_stop();
    atomic_store(&map_ooms, 0);
    atomic_store(&map_limits, 0);
    atomic_store(&map_other, 0);
    atomic_store(&largest_refusal, 0);
    atomic_store(&map_since, 0);
    atomic_store(&resumed, 0);
    atomic_store(&longest_us, 0);
    atomic_store(&first_us, 0);
    atomic_store(&first_bytes, 0);
    last_count = last_sample = last_resumed = 0;
    unsigned manual;
    if (!iz_direct_memory_settings(self, title, &manual, &saved)) return 0;
    if (manual) return manual;
    if (!saved.enabled || !self || strlen(self) >= sizeof nro) return 0;
    strcpy(nro, self);
    game = title;
    running = saved.next;
    repeats = last_look = 0;
    last_offset = 0;
    tried = failed = false;
    atomic_store(&visible, false);
    atomic_store(&refused, false);
    atomic_store(&reported, 0);
    atomic_store(&frames, 0);
    atomic_store_explicit(&active, true, memory_order_release);
    return running;
}

void iz_learn_report_seen(uint64_t bytes) {
    if (atomic_load_explicit(&active, memory_order_acquire) && bytes && !atomic_load_explicit(&reported, memory_order_relaxed))
        atomic_store_explicit(&reported, (unsigned)(bytes >> 20), memory_order_release);
}

void iz_learn_present_observable(void) {
    if (atomic_load_explicit(&active, memory_order_acquire)) atomic_store_explicit(&visible, true, memory_order_release);
}

void iz_learn_presented(void) {
    if (atomic_load_explicit(&active, memory_order_acquire) && atomic_load_explicit(&frames, memory_order_relaxed) < 60)
        atomic_fetch_add_explicit(&frames, 1, memory_order_relaxed);
}

void iz_learn_physical_refusal(void) {
    if (atomic_load_explicit(&active, memory_order_acquire)) atomic_store_explicit(&refused, true, memory_order_release);
}

static bool same_state(IzLearnedMemory a, IzLearnedMemory b) {
    return a.enabled == b.enabled && a.next == b.next && a.good_mask == b.good_mask && a.blocked == b.blocked;
}

static void remember(IzLearnedMemory next, const char *why) {
    if (same_state(saved, next)) return;
    if (!iz_update_game_learning(nro, game, &saved, &next)) {
        nx2_log("[memory] Learning update skipped: settings changed or the SD card could not be updated.\n");
        iz_learn_stop();
        return;
    }
    saved = next;
    nx2_log("[memory] %s; next Direct start: %u MiB (0 = Auto).\n", why, (uint64_t)saved.next);
}

void iz_learn_poll(void) {
    if (!atomic_load_explicit(&active, memory_order_acquire) || failed) return;
    IzLearnedMemory next = saved;
    if (atomic_exchange_explicit(&refused, false, memory_order_acq_rel)) {
        failed = true;
        if (running) {
            next.blocked = running;
            next.good_mask &= running == 9600 ? 1u : 0u;
            next.next = next.good_mask & 1u ? 8992 : 0;
        } else {
            /* Even Auto encountered real pressure. Discard a tentative increase for the next run. */
            next.next = 0;
        }
        remember(next, "Physical allocation refused");
    } else if (atomic_load_explicit(&frames, memory_order_acquire) >= 60) {
        next.next = running;
        if (running == 8992) next.good_mask |= 1;
        if (running == 9600) next.good_mask |= 2;
        remember(next, "Confirmed sustained presentation");
    }
}

void iz_learn_sample(unsigned look, bool in_main, uint64_t offset) {
    // Do not propose an even larger heap after the kernel hit a resource
    // limit. A recovered mapping does not blacklist the current profile.
    if (atomic_load_explicit(&map_limits, memory_order_acquire)) return;
    if (!atomic_load_explicit(&active, memory_order_acquire) || tried || failed || look >= 300) return;
    const unsigned mb = atomic_load_explicit(&reported, memory_order_acquire);
    if (!in_main || !mb || !atomic_load_explicit(&visible, memory_order_acquire) ||
        atomic_load_explicit(&frames, memory_order_acquire)) {
        repeats = 0;
        return;
    }
    if (repeats && look == last_look + 1 && offset == last_offset) ++repeats;
    else repeats = 1;
    last_offset = offset;
    last_look = look;
    /* The current watcher sleeps at least 100 ms between samples. */
    if (repeats != 101) return;
    tried = true;
    const unsigned proposal = mb < 8992 ? 8992 : mb < 9600 ? 9600 : 0;
    if (!proposal || (saved.blocked && proposal >= saved.blocked)) return;
    IzLearnedMemory next = saved;
    next.next = proposal;
    remember(next, "Startup repeated the same location in main before the first frame");
}
