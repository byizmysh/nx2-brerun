#include "nup_addon_report.h"
#include "nup_program_report.h"
// SPDX-License-Identifier: GPL-2.0-only
// Only the worker touches the report until the release/acquire handoff.
// The UI owns all dialog changes, even when B races the last file read.
static bool image_cancelled(void *context) {
    Browser *b = context;
    return atomic_load(&b->image_stop);
}

static void image_progress(void *context, uint64_t checked, uint64_t total, uint32_t file, uint32_t count) {
    Browser *b = context;
    atomic_store(&b->image_total,total);
    atomic_store(&b->image_count,count);
    atomic_store(&b->image_file,file);
    atomic_store(&b->image_bytes,checked);
}

// The menu owns the status string. Throttle redraws even on a large index.
static bool image_tick(Browser *b, uint64_t now) {
    if (!b->image_busy || !b->image_full || atomic_load(&b->image_stop)) return false;
    if (!b->image_start) b->image_start=now;
    if (now<b->image_redraw) return false;
    b->image_redraw=now+250000000;
    const uint64_t done=atomic_load(&b->image_bytes), total=atomic_load(&b->image_total);
    const unsigned file=atomic_load(&b->image_file), count=atomic_load(&b->image_count);
    if (!total || !file || !count || done>total) return false;
    const double seconds=(now-b->image_start)/1e9;
    char time[64]="";
    if (done && seconds>=1.0 && done<total) {
        const double left=(total-done)*seconds/done;
        if (left<=359999.0) {
            unsigned eta=(unsigned)left + (left>(unsigned)left);
            snprintf(time,sizeof time,"   ·   %.1f MiB/s   ·   %u:%02u left",done/1048576.0/seconds,eta/60,eta%60);
        }
    }
    snprintf(b->image_message,sizeof b->image_message,
        "Verifying %u / %u   ·   %.1f%%   ·   %.1f / %.1f MiB%s",
        file,count,100.0*done/total,done/1048576.0,total/1048576.0,time);
    b->diagnostic_status=b->image_message;
    return true;
}

static void check_image_worker(void *context) {
    Browser *b = context;
    b->image_ok = iz_check_game_image(b->image_path, false, b->image_title, &b->image_report, &b->image_error);
    atomic_store(&b->image_done, true);
}

static void start_image_check(Browser *b, const char *path, uint64_t id, bool full) {
    if (b->image_busy) return;
    b->diagnostic_ok = false;
    size_t n = strnlen(path, sizeof b->image_path);
    if (!n || n >= sizeof b->image_path) {
        b->diagnostic_status = "Invalid NUP path.";
        return;
    }
    memcpy(b->image_path, path, n + 1);
    b->image_title = id;
    b->image_full=full;
    b->image_start=b->image_redraw=0;
    atomic_init(&b->image_bytes,0);
    atomic_init(&b->image_total,0);
    atomic_init(&b->image_file,0);
    atomic_init(&b->image_count,0);
    b->image_report = (BrImageCheck){.cancelled=image_cancelled, .context=b,
        .verify=full ? br_verify_nup_data : NULL, .progress=full ? image_progress : NULL};
    b->image_error = NULL;
    atomic_init(&b->image_done, false);
    atomic_init(&b->image_stop, false);
    Result rc = threadCreate(&b->image_thread, check_image_worker, b, NULL, 0x40000, 0x32, -2);
    if (R_SUCCEEDED(rc)) {
        rc = threadStart(&b->image_thread);
        if (R_FAILED(rc)) threadClose(&b->image_thread);
    }
    b->image_busy = R_SUCCEEDED(rc);
    b->diagnostic_ok = b->image_busy;
    b->diagnostic_status = b->image_busy ?
        (full ? "Reading the NUP index before verifying file contents..." : "Checking NUP index and compression headers...") :
        "Could not start the file check. Close other tasks and retry.";
}

static void finish_image_check(Browser *b, bool stop) {
    if (!b->image_busy) return;
    if (stop) atomic_store(&b->image_stop, true);
    threadWaitForExit(&b->image_thread);
    threadClose(&b->image_thread);
    b->image_busy = false;
    b->diagnostic_ok = b->image_ok;
    if (atomic_load(&b->image_stop)) {
        b->diagnostic_ok = false;
        b->diagnostic_status = "File check cancelled.";
        return;
    }
    b->diagnostic_status = b->image_error;
    if (!b->image_report.text[0]) {
        if (!b->image_error) b->diagnostic_status = b->image_ok ? "NUP structure checked." : "Could not check the NUP.";
        return;
    }
    IzDiagnosticLog next = {.text=calloc(1,1)};
    if (!iz_append_diagnostic_note(&next, b->image_report.text)) {
        free(next.text);
        if (!b->image_error) b->diagnostic_status = "NUP checked. Not enough memory to display the report.";
        b->diagnostic_ok = false;
        return;
    }
    if (b->image_report.program_count) {
        char *programs = br_program_report(&b->image_report);
        if (!programs || !iz_append_diagnostic_note(&next, programs)) {
            b->diagnostic_status = "The program list did not fit in memory.";
            b->diagnostic_ok = false;
        }
        free(programs);
    }
    if (b->image_report.addon_count) {
        char *addons = br_addon_report(&b->image_report);
        if (!addons || !iz_append_diagnostic_note(&next, addons)) {
            b->diagnostic_status = "The DLC list did not fit in memory.";
            b->diagnostic_ok = false;
        }
        free(addons);
    }
    free(b->log.text);
    b->log = next;
    b->log_first = b->log_column = 0;
    b->log_profile_retry = false;
    b->log_export_name[0] = b->log_path[0] = 0;
    b->dialog = DIALOG_GAME_LOG;
}
