/* Only a failed recovery discovered when entering BreRun can be retried
 * here. A session staged later from this same launcher still belongs to the
 * game about to start, even if a pending journal is already visible. */
static void recovery_interrupted(Browser *b, const char *self, const char *reason) {
    b->recovery_retry = true;
    b->layered.support.usable = 0;
    snprintf(b->layered.support.why, sizeof b->layered.support.why, "%.*s",
             (int)sizeof b->layered.support.why - 1, reason);
    iz_layered_log_support(self, &b->layered.support);
    // Startup restores the previous dialog before it reports a failure.
    // Keep the library usable and the pending warning visible on every boot.
    // An explicit retry stays on the same row, including per-game Diagnostics.
    if (b->dialog == DIALOG_NONE || b->dialog == DIALOG_LAUNCH_ERROR) return;
    if (b->dialog != DIALOG_DIAGNOSTICS) open_diagnostics(b, false);
    b->diagnostic = DIAG_RECOVERY;
    b->diagnostic_ok = false;
    b->diagnostic_status = lfs_external_recovery_notice();
    if (!b->diagnostic_status)
        b->diagnostic_status = ui_label("Recovery failed. Keep the donor closed and check the restore log above.");
}

static bool open_pending_recovery(Browser *b) {
    if (!b->recovery_retry || b->dialog != DIALOG_NONE || b->view != VIEW_LIBRARY) return false;
    open_diagnostics(b, false);
    b->diagnostic = DIAG_RECOVERY;
    b->diagnostic_ok = false;
    b->diagnostic_status = lfs_external_recovery_notice();
    if (!b->diagnostic_status)
        b->diagnostic_status = ui_label("Keep the donor closed. Press A to retry or B to return to the library.");
    return true;
}

static void retry_previous_recovery(Browser *b, const char *self) {
    if (b->layered_work.active) return;
    const char *owner = lfs_external_recovery_notice();
    if (owner) {
        b->diagnostic_status = owner;
        b->diagnostic_ok = false;
        return;
    }
    if (!b->recovery_retry) {
        b->diagnostic_ok = true;
        b->diagnostic_status = ui_label("After closing the game, reopen BreRun to restore the donor.");
        return;
    }
    LfsSupport live = iz_path_observe(&b->layered.paths_grant);
    b->layered.support.confirmed_paths = live.confirmed_paths;
    const bool pending = lfs_in_place();
    const bool file_work = iz_return_pending() || lfs_language_pending();
    if (!pending && !file_work) {
        b->recovery_retry = false;
        b->layered.support = live;
        b->diagnostic_ok = true;
        b->diagnostic_status = ui_label("No recovery journal is pending.");
        return;
    }
    if (!live.usable && !file_work) {
        b->diagnostic_ok = false;
        b->diagnostic_status = ui_label("LayeredFS is unavailable. Reopen BreRun with a working host.");
        return;
    }
    b->layered.support = live;
    start_layered_work(b, self, LAYERED_RESTORE);
}
