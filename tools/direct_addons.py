"""Keep loose Switch 1 DLC resources separate from the base RomFS."""
from pathlib import Path


def configure_direct_addons(runtime, change):
    nsp, game = runtime / "nsp.c", runtime / "game.c"
    (runtime / 'addon_names.h').write_bytes((Path(__file__).resolve().parents[1] / "src/switch1/addon_names.h").read_bytes())
    start = 'static void folder_addons(const char *root, u64 title) {'
    change(nsp, start, '#include "addon_names.h"\n' + start)
    change(nsp, '    for (int i = 0; i < listed.n && naocs < AOC_MAX; i++) {',
           '''    // Prefer the canonical TitleID folder even if the file was listed first.
    for (int packed = 0; packed < 2; ++packed)
    for (int i = 0; i < listed.n && naocs < AOC_MAX; i++) {''')
    change(nsp, '        const u64 id = strtoull(e->d_name, &end, 16);',
           '''        unsigned number = br_addon_number(e->d_name, ".romfs");
        if (packed != !!number) continue;
        const u64 id = number ? base + number : strtoull(e->d_name, &end, 16);
        if (!number && (!end || *end || end - e->d_name != 16 ||
            strspn(e->d_name, "0123456789abcdefABCDEF") != 16)) continue;
        extern _Bool br_addon_enabled(u64, u64);
        if (!strncmp(root, "sdmc:/", 6) && !br_addon_enabled(title, id)) continue;
        u32 existing = 0;
        while (existing < naocs && aocs[existing].title != id) ++existing;
        if (existing != naocs) continue;
''', '        if ((id & ~0xFFFull) != base')
    change(nsp, 'snprintf(p, sizeof p, "%s/%s/romfs.bin", dir, e->d_name);',
           'snprintf(p, sizeof p, "%s/%s%s", dir, e->d_name, number ? "" : "/romfs.bin");')
    change(nsp, 'if (file_open(f, p) || !f->size) {', 'if (file_open(f, p)) {')
    change(nsp, 'if (file_read(f, 0, h, sizeof h) || ((u64 *)h)[0] != 0x50) {',
           'if (f->size < 80 || file_read(f, 0, h, sizeof h) || memcmp(h, (u64[]){0x50}, 8)) {')
    change(nsp, 'aoc/%s has no romfs.bin', 'aoc/%s could not be opened')
    change(nsp, 'aoc/%s/romfs.bin isn\'t a RomFS', 'aoc/%s has no valid RomFS header')
    # Capture actual per-image deltas, excluding files supplied by the DLC
    # itself or its updates. The final success marker follows all open checks.
    change(game, '    if (aoc_pkg_count)\n', '''    _Static_assert(NX2_AOC_MAX <= BR_ADDON_MAX, "DLC report capacity");
    BrAddonRun br_dlc __attribute__((cleanup(br_addon_finish)));
    br_addon_begin(&br_dlc, title, home);
    _Bool br_mods_off = 0, br_dlc_off = 0;
    if (aoc_pkg_count)
''')
    change(game, '        if (!strcmp(said, "off")) nx2_log("[mods]',
           '        br_mods_off = !strcmp(said, "off");\n        if (br_mods_off) nx2_log("[mods]')
    change(game, '        if (aoc_pkg_count && !strcmp(dlc, "off")) {',
           '''        br_dlc_off = !strcmp(dlc, "off");
        if (aoc_pkg_count && br_dlc_off) {''')
    change(game, '        r->index = index, r->title = first.title;',
           '''        r->index = index, r->title = first.title;
        br_dlc.report.failed = first.title;
        br_dlc.report.state = BR_ADDON_IMAGE_ERROR;''')
    change(game, '    if (rom_build(r)) {', '''    const u32 before_added = r->added, before_replaced = r->replaced;
        if (!br_apply_addons(&br_packs, index, r, nup.sd)) {
            br_dlc.report.state = BR_ADDON_MOD_ERROR;
            br_drop_addons(&br_packs);
            nx2_log("[mods] Could not read add-on %u's mods.\\n", (u64)index);
            return -1;
        }
        if (rom_build(r)) {''')
    change(game, '        rom_count++;\n        k = end;\n    }', '''        br_addon_built(&br_dlc, first.title, r->replaced - before_replaced, r->added - before_added);
        rom_count++;
        k = end;
    }
    br_drop_addons(&br_packs);''')
    change(game, '    read_test();\n    return 0;', '''    read_test();
    br_dlc.report.state = br_dlc_off ? BR_ADDON_OFF : br_mods_off ? BR_ADDON_MODS_OFF : BR_ADDON_READY;
    return 0;''')
    change(game, '    u64 at, age;\n    int open;', '    u64 at, age;\n    const Rom *owner;\n    int open;')
    change(game, 'static u32 loose_read(u64 which,', 'static u32 loose_read(const Rom *owner, u64 which,')
    change(game, '    nx2_fs_lock(&kept_lock);', '''    if (!owner || !owner->loose || which >= owner->loose_size) return 0x2EE202u;
    nx2_fs_lock(&kept_lock);''')
    change(game, 'kept[k].open && kept[k].at == which', 'kept[k].open && kept[k].owner == owner && kept[k].at == which')
    change(game, 'kept[slot].at = which;', 'kept[slot].at = which, kept[slot].owner = owner;')
    change(game, 'roms[0].loose + which', 'owner->loose + which')
    change(game, 'loose_read(e->at, in - e->data', 'loose_read(r, e->at, in - e->data')
    change(game, 'static u8 *rom_whole(const Ent *e)', 'static u8 *rom_whole(const Rom *owner, const Ent *e)')
    change(game, 'loose_read(e->at, 0, out', 'loose_read(owner, e->at, 0, out')
    change(game, 'rom_whole(table)', 'rom_whole(best_rom, table)')
    change(game, 'const Ent *pack = rom_find(best_rom,', 'const Rom *origin = best_rom;\n        const Ent *pack = rom_find(best_rom,')
    change(game, 'pack = rom_find(&roms[0],', 'pack = rom_find((origin = &roms[0]),')
    change(game, 'rom_whole(pack)', 'rom_whole(origin, pack)')
