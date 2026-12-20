bool iz_switch1_reserved_slots(const char *self, uint64_t title, unsigned *reserved) {
    char path[768];
    struct stat status;
    *reserved = 0;
    IzTitleDataCandidates roots;
    if (!iz_title_data_candidates(self, title, "", "", false, &roots)) return false;
    const char *families[] = {"saves", "backups", "saves/direct", "backups/direct"};
    for (unsigned n = 1; n <= 9; ++n) {
        bool available = true;
        for (size_t r = 0; available && r < roots.count; ++r) {
            for (size_t k = 0; k < sizeof families / sizeof *families; ++k) {
                int len = snprintf(path, sizeof path, "%s/%s/slot-%u", roots.paths[r], families[k], n);
                if (len < 0 || (size_t)len >= sizeof path) return false;
                if (!lstat(path, &status)) { available = false; break; }
                if (errno != ENOENT) return false;
            }
        }
        if (!available) *reserved |= 1u << n;
    }
    return true;
}

// A physical Direct slot always wins over a suggested number. Otherwise
// reserve a distinct number from the LayeredFS saves and snapshots on both
// app roots. Do not write anything when just browsing Saved data.
static unsigned switch1_direct_slot(const char *self, uint64_t title, const char *root,
                                    unsigned selected, bool explicit_slot) {
    if (!selected || selected > 9 || (title >> 56) != 1) return selected;
    char path[768];
    struct stat status;
    const unsigned start = selected;
    unsigned existing = 0;
    for (unsigned n = 1; n <= 9; ++n) {
        if (!iz_direct_slot_path(root, n, path, sizeof path)) return 0;
        if (!lstat(path, &status)) {
            if (!S_ISDIR(status.st_mode)) return 0;
            if (n == selected) return n;
            if (!existing) existing = n;
        } else if (errno != ENOENT) return 0;
    }
    if (existing && !explicit_slot) return existing;
    unsigned reserved;
    if (!iz_switch1_reserved_slots(self, title, &reserved)) return 0;
    for (unsigned step = 0; step < 9; ++step) {
        const unsigned n = (start - 1 + step) % 9 + 1;
        if (!(reserved & (1u << n))) return n;
    }
    return 0;
}
