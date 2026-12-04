// SPDX-License-Identifier: GPL-2.0-or-later
#include "settings.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define IZ "sdmc:/iz2s/modules/nx2-brerun"
#define KH "sdmc:/switch/nx2-brerun"
#define MARKER "sdmc:/iz2s/iz2sciv-sd-manifest.json"
#define TITLE UINT64_C(0x0100cd801ce5e000)
static char path[768];

static void folders(const char *name) {
    char copy[768];
    assert(strlen(name) < sizeof copy);
    strcpy(copy, name);
    for (char *p = copy + 1;; ++p) {
        if (*p && *p != '/') continue;
        const char saved = *p;
        *p = 0;
        assert(!mkdir(copy, 0700) || errno == EEXIST);
        *p = saved;
        if (!saved) break;
    }
}
static void write_file(const char *name, const char *content) {
    char parent[768];
    assert(strlen(name) < sizeof parent);
    strcpy(parent, name);
    char *slash = strrchr(parent, '/');
    assert(slash); *slash = 0; folders(parent);
    FILE *f = fopen(name, "wb"); assert(f);
    assert(fwrite(content, 1, strlen(content), f) == strlen(content));
    assert(!fclose(f));
}
static void expect_path(bool ok, const char *expected) {
    assert(ok);
    if (strcmp(path, expected)) fprintf(stderr, "got %s; expected %s\n", path, expected);
    assert(!strcmp(path, expected));
}
static void intact(const char *name, const char *expected) {
    char bytes[128] = {0};
    FILE *f = fopen(name, "rb"); assert(f);
    assert(fread(bytes, 1, sizeof bytes - 1, f) == strlen(expected));
    assert(!fclose(f) && !strcmp(bytes, expected));
}

static void check_shadowed_slot(const char *preferred, const char *alternate, uint64_t title) {
    char first[160], second[160], live[200], other[200], legacy[256];
    snprintf(first, sizeof first, "%s/contents/%016llX", preferred, (unsigned long long)title);
    snprintf(second, sizeof second, "%s/contents/%016llX", alternate, (unsigned long long)title);
    snprintf(live, sizeof live, "%s/saves/slot-1", second);
    snprintf(other, sizeof other, "%s/saves/slot-1", first);
    snprintf(legacy, sizeof legacy, "%s/nsz-%016llx/save-lfs/old-profile/progress", alternate, (unsigned long long)title);
    folders(live);
    folders(other);
    write_file(legacy, "archived first slot");

    expect_path(iz_title_data_path(KH "/nx2-brerun.nro", title, "nsz-", "-layeredfs", true, path, sizeof path), first);
    expect_path(iz_title_data_path(IZ "/launcher.nro", title, "nsz-", "-layeredfs", true, path, sizeof path), first);
    assert(!rmdir(live));
    write_file(live, "invalid numbered folder");
    assert(!iz_title_data_path(NULL, title, "nsz-", "-layeredfs", true, path, sizeof path));
    assert(!unlink(live));
    expect_path(iz_title_data_path(NULL, title, "nsz-", "-layeredfs", true, path, sizeof path), first);
    folders(live);
    char progress[256];
    snprintf(progress, sizeof progress, "%s/new-profile/progress", live);
    write_file(progress, "active first slot");
    expect_path(iz_title_data_path(NULL, title, "nsz-", "-layeredfs", true, path, sizeof path), second);
    intact(legacy, "archived first slot");
    intact(progress, "active first slot");
}

int main(void) {
    folders("sdmc:");
    assert(!strcmp(iz_install_root(), KH));
    expect_path(iz_app_data_path(IZ "/launcher.nro", "layered-status.txt", path, sizeof path), KH "/layered-status.txt");
    assert(iz_app_data_prepare(NULL));
    write_file(MARKER, "{\"format\":\"unknown\"}"); assert(!strcmp(iz_install_root(), KH));
    write_file(MARKER, "{\"nested\":{\"format\":\"iz2sciv.sd.v1\"}}"); assert(!strcmp(iz_install_root(), KH));
    write_file(MARKER, "{\"note\":\"format: iz2sciv.sd.v1\"}"); assert(!strcmp(iz_install_root(), KH));
    write_file(MARKER, "{\"format\":\"iz2sciv.sd.v1\"broken}"); assert(!strcmp(iz_install_root(), KH));
    write_file(MARKER, "{\"format\":\"iz2sciv.sd.v1"); assert(!strcmp(iz_install_root(), KH));
    write_file(MARKER, "{\"name\":\"IZ2SCiv core\",\"ignore\":[{\"format\":false}], \n\"format\" : \"iz2sciv.sd.v1\",\"panelVersion\":\"future\"}");
    assert(!strcmp(iz_install_root(), IZ));
    expect_path(iz_app_data_path(NULL, "standin.nso", path, sizeof path), IZ "/standin.nso");
    expect_path(iz_app_data_path(KH "/nx2-brerun.nro", "", path, sizeof path), IZ);
    expect_path(iz_app_data_path("SDMC:/SWITCH/NX2-BRERUN/NX2-BRERUN.NRO", "menu.cfg", path, sizeof path), IZ "/menu.cfg");
    expect_path(iz_sibling_path(KH "/nx2-brerun.nro", "nx2-brerun.nro", path, sizeof path), KH "/nx2-brerun.nro");
    expect_path(iz_app_data_path("sdmc:/custom/build.nro", "menu.cfg", path, sizeof path), "sdmc:/custom/menu.cfg");
    expect_path(iz_app_data_path("sdmc:/build.nro", "menu.cfg", path, sizeof path), "sdmc:/menu.cfg");
    assert(iz_app_data_prepare(NULL) && iz_app_data_prepare("sdmc:/custom/build.nro") && iz_app_data_prepare("sdmc:/build.nro"));
    assert(!iz_app_data_path("invalid", "menu.cfg", path, sizeof path));
    assert(!iz_app_data_path(NULL, "menu.cfg", path, 4));

    // Actual progress outranks an empty canonical directory in the other installation.
    write_file(KH "/contents/0100CD801CE5E000/saves/slot-1/00000000000000000000000000000001/profile.jkr", "tested slot bytes");
    write_file(KH "/contents/0100CD801CE5E000/layered.cfg", "slot=1\nsdsaves=1\n");
    write_file(IZ "/contents/0100CD801CE5E000/layered-log.txt", "new diagnostics only");
    write_file(IZ "/contents/0100CD801CE5E000/saves/slot-1/.brerun-runtime.txt", "initializing\n");
    folders(IZ "/contents/0100CD801CE5E000/saves/slot-1/00000000000000000000000000000001");
    expect_path(iz_title_data_path(IZ "/launcher.nro", TITLE, "nsz-", "-layeredfs", true, path, sizeof path), KH "/contents/0100CD801CE5E000");
    expect_path(iz_switch1_data_location(IZ "/launcher.nro", TITLE, path, sizeof path), KH "/contents/0100CD801CE5E000");
    expect_path(iz_switch1_data_path(IZ "/launcher.nro", TITLE, path, sizeof path), KH "/contents/0100CD801CE5E000");
    intact(KH "/contents/0100CD801CE5E000/saves/slot-1/00000000000000000000000000000001/profile.jkr", "tested slot bytes");

    // Both installations contain slots: selected root wins deterministically.
    write_file(IZ "/contents/0100CD801CE5E000/saves/slot-2/uid/file", "other slot");
    expect_path(iz_title_data_path(KH "/nx2-brerun.nro", TITLE, "nsz-", "-layeredfs", true, path, sizeof path), IZ "/contents/0100CD801CE5E000");
    expect_path(iz_title_data_path("launcher.nro", TITLE, "nsz-", "-layeredfs", true, path, sizeof path), IZ "/contents/0100CD801CE5E000");
    check_shadowed_slot(IZ, KH, UINT64_C(0x0100000000002000));
    assert(!unlink(MARKER));
    expect_path(iz_title_data_path(IZ "/launcher.nro", TITLE, "nsz-", "-layeredfs", true, path, sizeof path), KH "/contents/0100CD801CE5E000");
    expect_path(iz_title_data_path("launcher.nro", TITLE, "nsz-", "-layeredfs", true, path, sizeof path), KH "/contents/0100CD801CE5E000");
    check_shadowed_slot(KH, IZ, UINT64_C(0x0100000000003000));
    expect_path(iz_title_data_path("sdmc:/custom/build.nro", TITLE, "nsz-", "-layeredfs", true, path, sizeof path), "sdmc:/custom/contents/0100CD801CE5E000");

    // Native Switch 2 direct-loader save, loader settings and runtime home agree.
    write_file(IZ "/contents/0400000000001000/saves/direct/slot-1/account/data", "NUP save");
    write_file(IZ "/contents/0400000000001000/loader.cfg", "room=512\n");
    write_file(KH "/contents/0400000000001000/log.txt", "new log");
    expect_path(iz_game_data_path(KH "/nx2-brerun.nro", UINT64_C(0x0400000000001800), path, sizeof path), IZ "/contents/0400000000001000");
    expect_path(iz_game_save_path(KH "/nx2-brerun.nro", UINT64_C(0x0400000000001000), path, sizeof path), IZ "/contents/0400000000001000/saves/direct/slot-1");
    assert(iz_game_room(KH "/nx2-brerun.nro", UINT64_C(0x0400000000001000)) == 512);
    assert(!iz_game_data_path(KH "/nx2-brerun.nro", 0, path, sizeof path));
    assert(!iz_game_data_path(KH "/nx2-brerun.nro", TITLE, path, 4));
    write_file(IZ "/contents/0100000000001000/loader.cfg", "room=768\n");
    expect_path(iz_switch1_data_location(KH "/nx2-brerun.nro", UINT64_C(0x0100000000001000), path, sizeof path), IZ "/contents/0100000000001000");

    // Old shared global settings remain readable; a write creates only the
    // selected profile and preserves the previous file for its old installation.
    write_file("sdmc:/nx2-brerun/library.cfg", "save_slot=7\nauto_clean=off\n");
    IzLibrarySettings settings = iz_load_library_settings();
    assert(settings.save_slot == 7 && !settings.auto_clean);
    settings.save_slot = 3;
    assert(iz_save_library_settings(&settings));
    assert(iz_load_library_settings().save_slot == 3);
    intact("sdmc:/nx2-brerun/library.cfg", "save_slot=7\nauto_clean=off\n");
    write_file(MARKER, "{\"format\":\"iz2sciv.sd.v1\"}");
    assert(iz_load_library_settings().save_slot == 3); // other install's settings fallback
    settings.save_slot = 4;
    assert(iz_save_library_settings(&settings));
    assert(iz_load_library_settings().save_slot == 4);
    intact(IZ "/contents/0400000000001000/saves/direct/slot-1/account/data", "NUP save");
    puts("installation paths: marker, custom paths, existing slots and direct-loader settings passed");
}
