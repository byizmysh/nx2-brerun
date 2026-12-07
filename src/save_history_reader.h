#pragma once

// List and detail requests share one worker. Changing the requested page
// invalidates in-flight results without joining a blocked filesystem call.
typedef struct {
    Thread thread;
    UEvent wake;
    atomic_bool done, stopping;
    atomic_uint_fast64_t generation;
    uint64_t reading;
    bool started, busy, ok, list, default_app;
    IzSaveHistoryGame game;
    unsigned slot, shift, active;
    char path[IZ_HISTORY_PATH];
    IzSaveHistory history;
    IzSaveProfiles profiles;
} HistoryReader;

static bool read_history_list(HistoryReader *r);
static void history_profile_names_checked(IzSaveProfiles *profiles, IzSaveContinue run, void *context);

static bool history_read_current(void *context) {
    HistoryReader *r = context;
    return !atomic_load_explicit(&r->stopping, memory_order_acquire) &&
           r->reading == atomic_load_explicit(&r->generation, memory_order_acquire);
}

static void read_history(void *context) {
    HistoryReader *r = context;
    for (;;) {
        waitSingle(waiterForUEvent(&r->wake), UINT64_MAX);
        if (atomic_load_explicit(&r->stopping, memory_order_acquire)) return;
        if (r->list) {
            r->ok = history_read_current(r) && read_history_list(r);
            if (!history_read_current(r)) iz_save_history_free(&r->history);
        } else {
            r->ok = history_read_current(r) &&
                    iz_save_history_profiles_checked(r->path, &r->profiles, history_read_current, r);
            if (r->ok) history_profile_names_checked(&r->profiles, history_read_current, r);
            if (!history_read_current(r)) iz_save_profiles_free(&r->profiles);
        }
        atomic_store_explicit(&r->done, true, memory_order_release);
    }
}

static bool start_history_reader(HistoryReader *r) {
    if (r->started) return true;
    atomic_init(&r->generation, 0);
    atomic_init(&r->done, false);
    atomic_init(&r->stopping, false);
    Result rc = threadCreate(&r->thread, read_history, r, NULL, 0x20000, 0x32, -2);
    if (R_SUCCEEDED(rc)) {
        ueventCreate(&r->wake, true);
        rc = threadStart(&r->thread);
        if (R_FAILED(rc)) threadClose(&r->thread);
    }
    r->started = R_SUCCEEDED(rc);
    return r->started;
}

static void invalidate_history_read(HistoryReader *r) {
    if (r->started) atomic_fetch_add_explicit(&r->generation, 1, memory_order_acq_rel);
}

static void stop_history_reader(HistoryReader *r) {
    if (!r->started) return;
    atomic_store_explicit(&r->stopping, true, memory_order_release);
    ueventSignal(&r->wake);
    threadWaitForExit(&r->thread);
    threadClose(&r->thread);
    iz_save_profiles_free(&r->profiles);
    iz_save_history_free(&r->history);
    r->started = false;
}
