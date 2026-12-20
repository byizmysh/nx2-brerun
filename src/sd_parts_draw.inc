static void draw_sd_parts(const Browser *b) {
    game_menu_page(b->parts_join ? "Join archive parts" : "Split archive", display_name(&b->options_game), MENU_ICON_ARCHIVE);
    text(524, 248, ui_label("Source on microSD"), MUTED, PANEL, FOOTER_TEXT, 872);
    wrapped_title(524, 277, b->parts_source, FOOTER_TEXT, 872);
    text(524, 329, ui_label("New output on microSD"), MUTED, PANEL, FOOTER_TEXT, 872);
    wrapped_title(524, 358, b->parts_target, FOOTER_TEXT, 872);
    if (!b->parts_join && !b->parts_running && !b->parts_finished) {
        char size[72];
        static const unsigned mib[] = {512, 1024, 2048, 3072};
        snprintf(size, sizeof size, "‹  %u MiB  ›", mib[b->parts_size_index]);
        text(524, 419, ui_label("Part size"), MUTED, PANEL, FOOTER_TEXT, 872);
        text(524, 450, size, TEXT, PANEL, BODY_TEXT, 872);
    }
    if (b->parts_running) {
        char copied[40], total[40], line[176];
        const char *phases[] = {"1/3  Copying", "2/3  Checking the source", "3/3  Verifying the new copy"};
        const uint64_t size = b->parts_total, done = b->parts_shown;
        const unsigned phase = size && done >= size ? (done-size >= size ? 2 : 1) : 0;
        bytes_label(copied, sizeof copied, done - size * phase);
        bytes_label(total, sizeof total, size);
        snprintf(line, sizeof line, "%s / %s", copied, total);
        text(524, 506, phases[phase], TEAL, PANEL, BODY_TEXT, 872);
        if (size) {
            rect(524, 567, 872, 8, CONTROL);
            rect(524, 567, (int)(872.0 * done / (3.0 * size)), 8, TEAL);
            const uint64_t ns = armTicksToNs(armGetSystemTick() - b->parts_started);
            if (done && ns >= 1000000000) {
                const double speed = 1e9 * done / ns;
                const double left = (3.0 * size - done) / speed;
                if (left >= 0 && left < 360000) {
                    const unsigned seconds = (unsigned)left;
                    snprintf(line, sizeof line, "%s / %s   ·   %.1f MiB/s   ·   ~%u:%02u left",
                             copied,total,speed/1048576,seconds/60,seconds%60);
                }
            }
        }
        text(524, 597, line, MUTED, PANEL, FOOTER_TEXT, 872);
        if (atomic_load(&b->parts_stop))
            text(524, 645, ui_label("Stopping after the current block"), GOLD, PANEL, FOOTER_TEXT, 872);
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
        wrapped_title(524, 506, ui_label(status), BODY_TEXT, 872);
        if (b->parts_pending_exists) {
            text(524, 570, ui_label("Unfinished work"), MUTED, PANEL, FOOTER_TEXT, 872);
            wrapped_title(524, 598, b->parts_result.pending, FOOTER_TEXT, 872);
            text(524, 678, ui_label("Inspect in Files; remove unwanted pending data with FTP."), MUTED,
                 PANEL, FOOTER_TEXT, 872);
        }
    } else {
        char size[40], line[132];
        bytes_label(size,sizeof size,b->parts_total);
        snprintf(line,sizeof line,"New copy  ·  %s   ·   Originals will be kept",size);
        text(524, 522, line, TEXT, PANEL, BODY_TEXT, 872);
        text(524, 567, ui_label("Allow room for a second copy and filesystem overhead."), MUTED,
             PANEL, FOOTER_TEXT, 872);
    }
}
