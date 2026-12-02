#include "memory_learning.h"
#include "settings.h"

#include <stdatomic.h>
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

bool iz_learn_stop(void) {
    return atomic_exchange_explicit(&active, false, memory_order_acq_rel);
}

unsigned iz_learn_begin(const char *self, uint64_t title) {
    iz_learn_stop();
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
