#include "layered/session.h"
#include "settings.h"
#include "embedded_assets.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define KAI "sdmc:/switch/nx2-brerun"
#define IZ "sdmc:/iz2s/modules/nx2-brerun"
#define GAME "/contents/0000000000001000"
#define UID "0123456789abcdef0123456789abcdef"

bool iz_layered_free_space(uint64_t *out) { *out = 5000; return true; }
static void folder(const char *path) { assert(!mkdir(path, 0700)); }
static void write_text(const char *path, const char *value) {
    FILE *f = fopen(path, "wb");
    assert(f && fputs(value, f) >= 0 && !fclose(f));
}
static void amount(IzSpaceAmount actual, IzSpaceKind kind, uint64_t bytes) {
    assert(actual.kind == kind && actual.bytes == bytes);
}
static void verify(IzLayeredSession *l, const char *app, uint64_t module) {
    iz_layered_measure_space(l, app);
    amount(l->space.imported, IZ_SPACE_ESTIMATE, 1000);
    amount(l->space.prepared, IZ_SPACE_ESTIMATE, 100);
    amount(l->space.mods, IZ_SPACE_LIMIT, 8);
    amount(l->space.saves, IZ_SPACE_ESTIMATE, 5);
    amount(l->space.temporary, IZ_SPACE_LIMIT, module);
    amount(l->space.total, IZ_SPACE_LIMIT, 1113 + module);
    assert(l->space_checks_donor && l->free_known && l->free_bytes == 5000);
    assert(iz_space_shortfall(&l->space, 1000, 0) == 1100);
    assert(iz_space_shortfall(&l->space, 1100, 1100) == 0);
    assert(iz_space_warning(&l->space, 1000, 999, true) == IZ_SPACE_SHORT);
    assert(iz_space_warning(&l->space, 1000, 1099, true) == IZ_SPACE_SHORT);
    assert(iz_space_warning(&l->space, 1000, 1100, true) == IZ_SPACE_MAY_EXCEED);
    assert(iz_space_warning(&l->space, 1000, 999, false) == IZ_SPACE_NO_WARNING);
    assert(iz_space_warning(&l->space, 1000, 1113 + module, true) == IZ_SPACE_NO_WARNING);
}
int main(void) {
    size_t module;
    assert(iz_embedded_standin(&module) && module > 0);
    folder("sdmc:"); folder("sdmc:/switch"); folder(KAI); folder(KAI "/contents");
    folder("sdmc:/iz2s"); folder("sdmc:/iz2s/modules"); folder(IZ); folder(IZ "/contents");
    write_text(KAI "/standin.nso", "1234"); write_text(IZ "/standin.nso", "1234567");
    folder("game"); folder("game/mods"); folder("game/profiles"); folder("game/saves"); folder("game/backups"); folder("game/mods/A"); folder("game/mods/B");
    folder("game/mods/B/romfs"); folder("game/exefs_patches");
    write_text("game/profiles/selection.txt", "/slot=2\nA\nB\n");
    write_text("game/mods/A/about.txt", "not copied from flat sets");
    write_text("game/mods/unused", "disabled fallback");
    write_text("game/mods/A/duplicate", "111"); write_text("game/mods/B/romfs/duplicate", "22");
    write_text("game/exefs_patches/current", "abc");
    folder("game/saves/slot-1"); folder("game/saves/slot-1/" UID);
    write_text("game/saves/slot-1/" UID "/other_slot", "not used");
    folder("game/saves/slot-2"); folder("game/saves/slot-2/" UID);
    write_text("game/saves/slot-2/" UID "/save.bin", "coins");
    write_text("game/saves/slot-2/.diagnostic", "excluded from account snapshots");
    IzLayeredSession l = {.nsz = true, .id = 0x1000, .import_bytes = 1000, .import_exefs_bytes = 100, .profile_slot = 2,
                          .settings = {.mode = IZ_DONOR_TITLE, .donor = 0x2000, .slot = 1, .sdsaves = true}};
    assert(!rename("game", KAI GAME));
    assert(iz_title_data_path(KAI "/nx2-brerun.nro", l.id, "nsz-", "-layeredfs", true, l.data, sizeof l.data));
    assert(!strcmp(l.data, KAI GAME));
    verify(&l, KAI "/nx2-brerun.nro", module);
    assert(!rename(KAI GAME, IZ GAME));
    folder(KAI GAME); folder(KAI GAME "/saves"); folder(KAI GAME "/saves/slot-2"); folder(KAI GAME "/saves/slot-2/" UID);
    write_text(KAI GAME "/saves/slot-2/" UID "/other", "older save stays on the other installation");
    write_text("sdmc:/iz2s/iz2sciv-sd-manifest.json", "{\"format\":\"iz2sciv.sd.v1\"}");
    assert(iz_title_data_path(IZ "/launcher.nro", l.id, "nsz-", "-layeredfs", true, l.data, sizeof l.data));
    assert(!strcmp(l.data, IZ GAME));
    verify(&l, IZ "/launcher.nro", module);
    assert(!unlink(IZ "/standin.nso"));
    verify(&l, KAI "/nx2-brerun.nro", module);
    assert(!strcmp(l.data, IZ GAME));
    folder(IZ "/standin.nso");
    iz_layered_measure_space(&l, KAI "/nx2-brerun.nro");
    amount(l.space.temporary, IZ_SPACE_LIMIT, module);
    assert(!rmdir(IZ "/standin.nso"));
    write_text(IZ "/standin.nso", "1234567");
    l.profile_slot = -1;
    iz_layered_measure_space(&l, IZ "/launcher.nro");
    amount(l.space.saves, IZ_SPACE_UNKNOWN, 0);
    l.profile_slot = 2;
    assert(!rename(IZ GAME "/mods", IZ GAME "/unused-mods"));
    assert(!symlink("missing-library", IZ GAME "/mods"));
    amount(iz_space_mod_files(IZ GAME, false), IZ_SPACE_UNKNOWN, 0);
    assert(!unlink(IZ GAME "/mods") && !rename(IZ GAME "/unused-mods", IZ GAME "/mods"));
    folder(IZ GAME "/.brerun-mod-import");
    amount(iz_space_mod_files(IZ GAME, false), IZ_SPACE_UNKNOWN, 0);
    assert(!rmdir(IZ GAME "/.brerun-mod-import"));
    strcpy(l.nsz_cache, "existing import"); l.copy_bytes = 200; l.clean_once = true;
    l.preview_ready = true; l.preview.donor = 0x2000;
    iz_layered_measure_space(&l, IZ "/launcher.nro");
    amount(l.space.imported, IZ_SPACE_ESTIMATE, 0);
    amount(l.space.prepared, IZ_SPACE_ESTIMATE, 200);
    amount(l.space.mods, IZ_SPACE_ESTIMATE, 0);
    amount(l.space.saves, IZ_SPACE_UNKNOWN, 0); amount(l.space.total, IZ_SPACE_UNKNOWN, 0);
    l.preview.donor = l.id; l.preview.self = true;
    iz_layered_measure_space(&l, IZ "/launcher.nro");
    amount(l.space.total, IZ_SPACE_ESTIMATE, 200);
    strcpy(l.folder, "ready"); iz_layered_measure_space(&l, IZ "/launcher.nro");
    amount(l.space.total, IZ_SPACE_ESTIMATE, 0);
    l.clean_once = false;
    assert(!symlink("missing-file", IZ GAME "/mods/A/broken"));
    amount(iz_space_mod_files(IZ GAME, false), IZ_SPACE_UNKNOWN, 0);
    amount(iz_space_slot_files(IZ GAME, 3), IZ_SPACE_ESTIMATE, 0);
    assert(!symlink("missing", IZ GAME "/saves/slot-2/" UID "/bad"));
    amount(iz_space_slot_files(IZ GAME, 2), IZ_SPACE_UNKNOWN, 0);
    uint64_t threshold = UINT64_C(4) << 30;
    amount(iz_space_first_kit(threshold + 10, 10), IZ_SPACE_ESTIMATE, 10);
    amount(iz_space_first_kit(threshold * 4 + 128, 128), IZ_SPACE_ESTIMATE, 128);
    amount(iz_space_first_kit(threshold + 9, 10), IZ_SPACE_ESTIMATE, 10);
    amount(iz_space_first_kit(10, 10), IZ_SPACE_UNKNOWN, 0);
    l.space.imported = (IzSpaceAmount){UINT64_MAX, IZ_SPACE_ESTIMATE};
    l.space.prepared = (IzSpaceAmount){1, IZ_SPACE_ESTIMATE};
    amount(iz_space_total(&l.space), IZ_SPACE_UNKNOWN, 0);
    assert(iz_space_shortfall(&l.space, 0, UINT64_MAX) == 1);
    assert(iz_space_shortfall(&l.space, 0, 0) == UINT64_MAX);
    assert(iz_space_after_replacement(UINT64_MAX - 2, 9) == UINT64_MAX);
    puts("Preparation space: both data layouts, split threshold, staged payload counted once, mod overlap, selected slot, self and exchange routes, unreadable files and overflow passed.");
}
