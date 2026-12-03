static void draw_nup_prepare(const Browser *b) {
    rounded_panel(464, 183, 992, 749, 24, PANEL, 0x111a2a);
    text(524, 222, ui_label("Prepare for LayeredFS"), TEXT, PANEL, TITLE_TEXT, 872);
    rect(524, 290, 872, 1, OUTLINE);
    text(524, 316, ui_label("Original NUP on microSD"), MUTED, PANEL, FOOTER_TEXT, 872);
    wrapped_title(524, 344, b->nup_source, FOOTER_TEXT, 872);
    text(524, 407, ui_label("Separate prepared folder"), MUTED, PANEL, FOOTER_TEXT, 872);
    wrapped_title(524, 435, b->nup_target, FOOTER_TEXT, 872);
    if (b->nup_needed) {
        char needed[40], free[40], detail[128];
        bytes_label(needed, sizeof needed, b->nup_needed);
        if (b->nup_free_known) {
            bytes_label(free, sizeof free, b->nup_free);
            snprintf(detail, sizeof detail, "%s %s  ·  %s %s", ui_label("Needed"), needed,
                     ui_label("Available"), free);
        } else snprintf(detail, sizeof detail, "%s %s", ui_label("Needed"), needed);
        text(524, 512, detail, TEXT, PANEL, BODY_TEXT, 872);
    }
    if (b->nup_checking || b->nup_starting || b->nup_retiring) {
        text(524, 614, ui_label(b->nup_retiring ? "Preserving unfinished NUP files…" :
             "Checking NUP and free space…"), TEAL, PANEL, BODY_TEXT, 872);
        if (b->nup_back_requested)
            text(524, 668, ui_label("Returning when the check finishes"), GOLD, PANEL, FOOTER_TEXT, 872);
    } else if (b->nup_running) {
        text(524, 602, ui_label(b->nup_progress.stage), TEAL, PANEL, BODY_TEXT, 872);
        if (b->nup_progress.total) {
            const uint64_t done = b->nup_progress.done < b->nup_progress.total ?
                b->nup_progress.done : b->nup_progress.total;
            rect(524, 670, 872, 9, CONTROL);
            rect(524, 670, (int)(872.0 * done / b->nup_progress.total), 9, TEAL);
            char copied[40], total[40], line[96];
            bytes_label(copied, sizeof copied, done);
            bytes_label(total, sizeof total, b->nup_progress.total);
            snprintf(line, sizeof line, "%s / %s", copied, total);
            text(524, 700, line, MUTED, PANEL, FOOTER_TEXT, 872);
        }
        if (b->nup_cancel_requested)
            text(524, 759, ui_label("Stopping after the current block"), GOLD, PANEL, FOOTER_TEXT, 872);
    } else {
        if (b->nup_message[0])
            wrapped_title(524, 604, ui_label(b->nup_message), BODY_TEXT, 872);
        else if (b->nup_ready)
            text(524, 614, ui_label("Press A to prepare the separate LayeredFS folder."), TEAL,
                 PANEL, BODY_TEXT, 872);
        if (b->nup_unready) {
            text(524, 746, ui_label(b->nup_retirable ?
                 "A: preserve incomplete folder and retry  ·  X: inspect files" :
                 "X: inspect files. This folder needs manual review."),
                 GOLD, PANEL, FOOTER_TEXT, 872);
        } else if (b->nup_orphan.present && !b->nup_retained[0]) {
            char bytes[40], detail[128];
            bytes_label(bytes, sizeof bytes, b->nup_orphan.bytes);
            snprintf(detail, sizeof detail, "%s · %s %s", ui_label(b->nup_orphan.verified ?
                     "Verified unfinished work" : "Unverified temporary files"),
                     ui_label("Files"), bytes);
            text(524, 719, detail, GOLD, PANEL, FOOTER_TEXT, 872);
            wrapped_title(524, 748, b->nup_orphan.path, FOOTER_TEXT, 872);
            text(524, 834, ui_label(b->nup_orphan.verified && b->nup_orphan.count == 1 ?
                 "A: preserve this work and retry  ·  X: inspect files" :
                 "Inspect these files before any manual cleanup."), MUTED,
                 PANEL, FOOTER_TEXT, 872);
        } else if (b->nup_success || b->nup_existing) {
            text(524, 730, ui_label("A: open for launch  ·  Y: open mods"), TEAL, PANEL, BODY_TEXT, 872);
        } else {
            text(524, 749, ui_label("The original NUP stays on microSD."), MUTED,
                 PANEL, FOOTER_TEXT, 872);
        }
    }
    if (b->nup_retained[0]) {
        text(524, 801, ui_label("Unfinished work preserved at:"), GOLD, PANEL, FOOTER_TEXT, 872);
        wrapped_title(524, 830, b->nup_retained, FOOTER_TEXT, 872);
    }
}
