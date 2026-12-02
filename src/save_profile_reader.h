#pragma once

// Only the reader touches the in-flight path and profile array until done is
// released. Closing Details invalidates the request without waiting for SD.
typedef struct {
    Thread thread;
    UEvent wake;
    atomic_bool done, stopping;
    atomic_uint_fast64_t generation;
    uint64_t reading;
    bool started, busy, ok;
    char path[IZ_HISTORY_PATH];
    IzSaveProfiles profiles;
} SaveProfileReader;

static void history_profile_names_checked(IzSaveProfiles *profiles, IzSaveContinue run, void *context);

static bool profile_read_current(void *context) {
    SaveProfileReader *r = context;
    return !atomic_load_explicit(&r->stopping, memory_order_acquire) &&
           r->reading == atomic_load_explicit(&r->generation, memory_order_acquire);
}

static void read_slot_profiles(void *context) {
    SaveProfileReader *r = context;
    for (;;) {
        waitSingle(waiterForUEvent(&r->wake), UINT64_MAX);
        if (atomic_load_explicit(&r->stopping, memory_order_acquire)) return;
        r->ok = profile_read_current(r) &&
                iz_save_history_profiles_checked(r->path, &r->profiles, profile_read_current, r);
        if (r->ok) history_profile_names_checked(&r->profiles, profile_read_current, r);
        if (!profile_read_current(r)) iz_save_profiles_free(&r->profiles);
        atomic_store_explicit(&r->done, true, memory_order_release);
    }
}

static bool start_profile_reader(SaveProfileReader *r) {
    if (r->started) return true;
    atomic_init(&r->generation, 0);
    atomic_init(&r->done, false);
    atomic_init(&r->stopping, false);
    Result rc = threadCreate(&r->thread, read_slot_profiles, r, NULL, 0x20000, 0x32, -2);
    if (R_SUCCEEDED(rc)) {
        ueventCreate(&r->wake, true);
        rc = threadStart(&r->thread);
        if (R_FAILED(rc)) threadClose(&r->thread);
    }
    r->started = R_SUCCEEDED(rc);
    return r->started;
}

static void invalidate_profile_read(SaveProfileReader *r) {
    if (r->started) atomic_fetch_add_explicit(&r->generation, 1, memory_order_acq_rel);
}

static void stop_profile_reader(SaveProfileReader *r) {
    if (!r->started) return;
    atomic_store_explicit(&r->stopping, true, memory_order_release);
    ueventSignal(&r->wake);
    threadWaitForExit(&r->thread);
    threadClose(&r->thread);
    iz_save_profiles_free(&r->profiles);
    r->started = false;
}
