static void draw_sd_parts(const Browser *b) {
    rounded_panel(464, 251, 992, 663, 24, PANEL, 0x111a2a);
    text(524, 294, ui_label(b->parts_join ? "Join archive parts" : "Split archive"), TEXT, PANEL, TITLE_TEXT, 872);
    rect(524, 367, 872, 1, OUTLINE);
    text(524, 392, ui_label("Source on microSD"), MUTED, PANEL, FOOTER_TEXT, 872);
    wrapped_title(524, 421, b->parts_source, FOOTER_TEXT, 872);
    text(524, 473, ui_label("New output on microSD"), MUTED, PANEL, FOOTER_TEXT, 872);
    wrapped_title(524, 502, b->parts_target, FOOTER_TEXT, 872);
    if (!b->parts_join && !b->parts_running && !b->parts_finished) {
        char size[72];
        static const unsigned mib[] = {512, 1024, 2048, 3072};
        snprintf(size, sizeof size, "‹  %u MiB  ›", mib[b->parts_size_index]);
        text(524, 563, ui_label("Part size"), MUTED, PANEL, FOOTER_TEXT, 872);
        text(524, 594, size, TEXT, PANEL, BODY_TEXT, 872);
    }
    if (b->parts_running) {
        char copied[40], total[40], line[96];
        bytes_label(copied, sizeof copied, b->parts_shown);
        bytes_label(total, sizeof total, b->parts_total);
        snprintf(line, sizeof line, "%s / %s", copied, total);
        text(524, 650, ui_label("Copying and verifying"), TEAL, PANEL, BODY_TEXT, 872);
        if (b->parts_total) {
            rect(524, 711, 872, 8, CONTROL);
            rect(524, 711, (int)(872.0 * b->parts_shown / b->parts_total), 8, TEAL);
        }
        text(524, 741, line, MUTED, PANEL, FOOTER_TEXT, 872);
        if (atomic_load(&b->parts_stop))
            text(524, 789, ui_label("Stopping after the current block"), GOLD, PANEL, FOOTER_TEXT, 872);
    } else if (b->parts_finished) {
        const char *status = "SD write or verification failed. Pending data was kept.";
        if (b->parts_result.status == IZ_SD_PARTS_OK)
            status = "Verified output ready. Original files were kept.";
        else if (b->parts_result.status == IZ_SD_PARTS_EXISTS)
            status = "Output or unfinished work exists. Choose a new name.";
        else if (b->parts_result.status == IZ_SD_PARTS_NO_SPACE)
            status = "Not enough free space for the new copy.";
        else if (b->parts_result.status == IZ_SD_PARTS_LARGE_CONFIRM)
            status = "Over 4 GiB: FAT32 cannot hold one file. On exFAT, press A to try. The original parts stay in place.";
        else if (b->parts_result.status == IZ_SD_PARTS_INTERRUPTED)
            status = "Stopped. Unfinished work remains on microSD.";
        else if (b->parts_result.status == IZ_SD_PARTS_CHANGED)
            status = "Source changed during copying. Unfinished work was kept.";
        else if (b->parts_result.status == IZ_SD_PARTS_INVALID)
            status = "Archive parts or destination are invalid.";
        wrapped_title(524, 650, ui_label(status), BODY_TEXT, 872);
        if (b->parts_pending_exists) {
            text(524, 714, ui_label("Unfinished work"), MUTED, PANEL, FOOTER_TEXT, 872);
            wrapped_title(524, 742, b->parts_result.pending, FOOTER_TEXT, 872);
            text(524, 822, ui_label("Inspect in Files; remove unwanted pending data with FTP."), MUTED,
                 PANEL, FOOTER_TEXT, 872);
        }
    } else {
        text(524, 666, ui_label("The original files stay in place."), TEXT, PANEL, BODY_TEXT, 872);
        text(524, 711, ui_label("Allow room for a second copy and filesystem overhead."), MUTED,
             PANEL, FOOTER_TEXT, 872);
    }
}
