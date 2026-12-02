#pragma once

#include "modsets.h"

// Each request captures the current mod order before the reader starts.
// Only the latest request may publish results, even if a read holds up cancellation.
typedef struct {
    Thread thread;
    atomic_bool done, cancel;
    IzModFiles *pending, *active, *result;
    int row;
    bool unavailable;
} ModFilesReader;

static bool modfiles_read_current(void *context) {
    ModFilesReader *reader = context;
    return !atomic_load_explicit(&reader->cancel, memory_order_acquire);
}

static void run_modfiles_reader(void *context) {
    ModFilesReader *reader = context;
    iz_modfiles_read(reader->active, modfiles_read_current, reader);
    atomic_store_explicit(&reader->done, true, memory_order_release);
}

static void cancel_modfiles_read(ModFilesReader *reader) {
    if (reader->active) atomic_store_explicit(&reader->cancel, true, memory_order_release);
    iz_modfiles_free(reader->result);
    iz_modfiles_free(reader->pending);
    reader->result = reader->pending = NULL;
    reader->unavailable = false;
}

static void request_modfiles(ModFilesReader *reader, const char *data, int row) {
    cancel_modfiles_read(reader);
    reader->row = row;
    reader->pending = iz_modfiles_create(data, row);
    reader->unavailable = !reader->pending;
}

static bool poll_modfiles_reader(ModFilesReader *reader) {
    bool changed = false;
    if (reader->active && atomic_load_explicit(&reader->done, memory_order_acquire)) {
        threadWaitForExit(&reader->thread);
        threadClose(&reader->thread);
        if (modfiles_read_current(reader)) {
            reader->result = reader->active;
            changed = true;
        } else iz_modfiles_free(reader->active);
        reader->active = NULL;
    }
    if (reader->active || !reader->pending) return changed;
    reader->active = reader->pending;
    reader->pending = NULL;
    atomic_init(&reader->done, false);
    atomic_init(&reader->cancel, false);
    Result rc = threadCreate(&reader->thread, run_modfiles_reader, reader, NULL, 0x20000, 0x32, -2);
    if (R_SUCCEEDED(rc)) {
        rc = threadStart(&reader->thread);
        if (R_FAILED(rc)) threadClose(&reader->thread);
    }
    if (R_SUCCEEDED(rc)) return changed;
    iz_modfiles_free(reader->active);
    reader->active = NULL;
    reader->unavailable = true;
    return true;
}

static void stop_modfiles_reader(ModFilesReader *reader) {
    cancel_modfiles_read(reader);
    if (reader->active) {
        threadWaitForExit(&reader->thread);
        threadClose(&reader->thread);
        iz_modfiles_free(reader->active);
        reader->active = NULL;
    }
}
