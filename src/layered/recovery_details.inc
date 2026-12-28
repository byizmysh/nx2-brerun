// SPDX-License-Identifier: GPL-2.0-or-later
// A read-only view of the current records. Never run the recovery worker,
// open a save, or use the highlighted library entry as the recovery target.
bool lfs_recovery_details(char *out, size_t capacity) {
    if (!out || !capacity) return false;
    const int records = launch_recorded();
    const char *owner = lfs_external_recovery_notice();
    const bool files = iz_return_pending(), parts = iz_split_pending(), language = lfs_language_pending();
    const int ours = BR_RECORD_ACTIVE | BR_RECORD_PREVIOUS;
    const int legacy = BR_RECORD_LAYERED | BR_RECORD_OLD;
    const char *next = NULL;
    char account[512] = "";
    if (owner || records == IZ_EXTERNAL_LFS_BUSY) {
        next = owner ? owner : "Another launcher has a pending recovery. Close the game and reopen that launcher.";
    } else if (records < 0) {
        next = "Check both BreRun installations and the SD card. A recovery record is unavailable or in conflict.";
    } else if (records && files) {
        next = "File return and a launch record are both pending. Keep the donor closed and review the restore log.";
    } else if (records & ours) {
        BrLaunchState s;
        if (state_read(&s) != 1 || s.journal_source != ((records & BR_RECORD_ACTIVE) ? BR_RECORD_ACTIVE : BR_RECORD_PREVIOUS)) {
            next = "The BreRun record is unreadable or changed. Keep all copies and check the SD card.";
        } else {
            const u64 active = folder_of(iz_other_running_program());
            const bool running = active && (s.folder == active || folder_of(s.donor) == active ||
                (s.report_nonce && (folder_of(s.report_donor) == active || folder_of(s.report_program) == active)));
            const char *route = s.saves ? "Donor save exchange" : s.sdsaves ? "Direct to SD card" : "No save exchange recorded";
            char game[56] = "";
            if (s.report_nonce && s.report_game)
                snprintf(game, sizeof game, "Game     %016llX\n", (unsigned long long)s.report_game);
            int n = snprintf(account, sizeof account,
                "BreRun record    %s\n%sDonor folder     %016llX\nSave route       %s\n"
                "Game files       %s\nDonor folder set aside    %s\nCheckpoint    %s\n",
                s.journal_source == BR_RECORD_ACTIVE ? "Current" : "Previous copy", game,
                (unsigned long long)s.folder, route, s.content_restored ? "Return recorded" : "Return not confirmed",
                s.kept ? "Yes" : "No",
                s.content_restored ? "Files returned. Final recovery still pending." :
                s.saves && s.save_started ? "Save exchange started. Keep both copies." :
                "Session recorded. File return not confirmed.");
            if (n < 0 || (size_t)n >= sizeof account) return false;
            next = running ? "The donor is still open. Close it from HOME before retrying." :
                records & legacy ? "Multiple launch records. Review the restore log before retrying." :
                "Keep the donor closed. Press B, then A to retry recovery in BreRun.";
        }
    } else if (records || files || parts || language) {
        next = "Close the game. Press B, then A to resume the pending work.";
    } else next = "No record found. Press B, then A to check again.";
    // Report only durable checkpoints. A completed file return alone does not
    // establish that the donor save exchange has also been restored.
    const char *source = owner || records == IZ_EXTERNAL_LFS_BUSY ? "External / conflicting launcher" :
        records < 0 ? "Unknown (check microSD)" :
        records || files || parts || language ? "BreRun" : "None";
    const int n = snprintf(out, capacity,
        "LayeredFS recovery  /  Read-only check\nOwner    %s\n\n%s\n\n%s"
        "File return    %s    Split files    %s    Language    %s\n\n"
        "Keep all recovery records, original folders and save backups.\n"
        "For the last attempt, open LayeredFS restore log in Diagnostics.\n",
        source, next, account, files ? "Pending" : "None", parts ? "Pending" : "None", language ? "Pending" : "None");
    return n > 0 && (size_t)n < capacity;
}
