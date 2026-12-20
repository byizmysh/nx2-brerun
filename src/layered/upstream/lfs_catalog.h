// SPDX-License-Identifier: GPL-2.0-or-later
// The list describes HOME records. Preview and launch still check eligibility.
typedef struct {
    u64 id;
    uint8_t family, current, blocked, rank;
} CatalogTitle;

// Some Editions have only a HOME record. When both records exist, a
// removed card or an archived program must also block the final launch.
static int donor_available(u64 home, u64 program) {
    return usable(home) && (program == home || !has(program) || usable(program));
}

static int switch2_catalog(int kind, u64 game, int self, u64 excluded, u64 *ids, char (*names)[80],
                           LfsStartupUser *users, int max, const LfsPreview *preview) {
    CatalogTitle rows[sizeof lfs_ids / sizeof *lfs_ids + 1];
    int count = 0;
    if (max <= 0) return 0;
    // A live 04 program can be represented solely by a 01 HOME record.
    // Keep that record for its name. Never invent a launchable application.
    const int live = (live_program_id >> 56) == 4 && lfs_host;
    for (int k = live && !has(lfs_host) ? -1 : 0; k < lfs_n; ++k) {
        const u64 d = k < 0 ? lfs_host : lfs_ids[k];
        if (!d || !listed(d)) continue;
        int duplicate = 0;
        for (int i = 0; i < count; ++i)
            if (folder_of(rows[i].id) == folder_of(d)) { duplicate = 1; break; }
        if (duplicate) continue;
        CatalogTitle row = {.id = d, .current = live && folder_of(d) == folder_of(lfs_host)};
        if (is_native(d)) row.family = LFS_FAMILY_NATIVE;
        else if (is_edition(d) || ((d >> 56) == 1 && !is_compat(d))) row.family = LFS_FAMILY_EDITION;
        else if ((d >> 56) == 1) row.family = LFS_FAMILY_SWITCH1;

        const u64 program = switch2_program(kind, game, d);
        if (k < 0) row.blocked = LFS_DONOR_NO_RECORD;
        else if (excluded && (folder_of(d) == folder_of(excluded) || folder_of(program) == folder_of(excluded)))
            row.blocked = LFS_DONOR_REJECTED;
        else if (program != d && folder_of(program) == folder_of(game)) row.blocked = LFS_DONOR_SAME_PROGRAM;
        else if (!self && folder_of(d) == folder_of(game)) row.blocked = LFS_DONOR_SELF;
        else if (program == d && !of_kind(kind, d, 0))
            row.blocked = row.family == LFS_FAMILY_EDITION && !is_edition(d)
                ? LFS_DONOR_EDITION_UNKNOWN : LFS_DONOR_PLATFORM;
        else if (!donor_available(d, program)) row.blocked = LFS_DONOR_MISSING;

        // The current game comes first, including verified Editions.
        if (row.current && !row.blocked) row.rank = 0;
        else if (kind == 2 && row.family == LFS_FAMILY_NATIVE) row.rank = row.blocked ? 2 : 1;
        else if (kind == 3 && row.family == LFS_FAMILY_EDITION) row.rank = row.blocked ? 2 : 1;
        else if (row.current) row.rank = 3;
        else if (!row.blocked || row.family == LFS_FAMILY_EDITION) row.rank = 4;
        else if (row.family == LFS_FAMILY_NATIVE) row.rank = 5;
        else if (row.family == LFS_FAMILY_SWITCH1) row.rank = 6;
        else row.rank = 7;
        int pos = count++;
        while (pos && rows[pos - 1].rank > row.rank) { rows[pos] = rows[pos - 1]; --pos; }
        rows[pos] = row;
    }
    if (count > max) count = max;
    for (int i = 0; i < count; ++i) {
        const CatalogTitle row = rows[i];
        ids[i] = row.id;
        name_and_user_of(row.id, names[i], sizeof names[i], users + i);
        if (!names[i][0]) snprintf(names[i], sizeof names[i], "%016llx", (unsigned long long)row.id);
        users[i].family = row.family;
        users[i].current = row.current;
        users[i].blocked = row.blocked;
        const int selected = preview->donor == row.id;
        users[i].low_memory = selected && preview->native_memory_small;
        // Only the active host needs an additional resource read. Never use
        // a pointer to a previous launch request in this worker.
        if (row.current && !row.blocked && folder_of(row.id) != folder_of(game)) {
            const u64 program = switch2_program(kind, game, row.id);
            const int fit = donor_resources(program, preview->requested_srs, preview->requested_stack);
            if (fit == IZ_DONOR_MEMORY_SMALL) users[i].low_memory = 1;
            users[i].recommended = fit == IZ_DONOR_MEMORY_FITS && !users[i].low_memory &&
                !br_donor_logo_risk(preview->game_logo, users[i]) &&
                !(selected && preview->services[0]);
        }
    }
    return count;
}
