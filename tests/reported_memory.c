#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "settings.h"
#include "game_memory.h"

int main(void) {
    char dir[] = "/tmp/brerun-reported-XXXXXX", self[160], cfg[192], game[160];
    assert(mkdtemp(dir));
    snprintf(self, sizeof self, "%s/nx2-brerun.nro", dir);
    const uint64_t id = IZ_OCARINA_TITLE_ID;
    assert(iz_game_data_path(self, id, game, sizeof game));
    snprintf(cfg, sizeof cfg, "%s/loader.cfg", game);
    IzGameSettings defaults = iz_load_game_settings(self, id, false);
    assert(defaults.reported_mib == 0);
    uint64_t physical = UINT64_C(8958) << 20;
    assert(iz_visible_game_heap(0, physical) == physical);
    for (unsigned setting = IZ_REPORTED_MIN_MIB; setting <= IZ_REPORTED_MAX_MIB; setting += 128) {
        IzGameSettings chosen = defaults;
        chosen.reported_mib = setting;
        assert(iz_save_game_settings(self, id, false, &chosen));
        assert(iz_game_reported_mib(self, id) == setting);
        assert(iz_load_game_settings(self, id, false).reported_mib == setting);
        assert(iz_visible_game_heap(setting, physical) == (uint64_t)setting << 20);
    }
    IzGameSettings invalid = defaults;
    invalid.reported_mib = IZ_REPORTED_MAX_MIB + 1;
    assert(!iz_save_game_settings(self, id, false, &invalid));
    invalid.reported_mib = IZ_REPORTED_MIN_MIB;
    assert(!iz_save_game_settings(self, id, true, &invalid));
    assert(!iz_load_game_settings(self, id, true).reported_mib);
    FILE *f = fopen(cfg, "a");
    assert(f && fputs("reported_mib=12289\nreported_mib=512\nreported_mib=-2\n", f) >= 0 && !fclose(f));
    assert(iz_game_reported_mib(self, id) == IZ_REPORTED_MAX_MIB);
    assert(iz_save_game_settings(self, id, false, &defaults));
    assert(!iz_game_reported_mib(self, id));
    assert(iz_step_reported_mib(0, -128) == 0);
    assert(iz_step_reported_mib(0, 1024) == 2048);
    assert(iz_step_reported_mib(2048, -128) == 0);
    assert(iz_step_reported_mib(2176, -1024) == 2048);
    assert(iz_step_reported_mib(2176, 1024) == 3200);
    assert(iz_step_reported_mib(12288, 128) == 12288);
    assert(unlink(cfg) == 0 && rmdir(game) == 0 && rmdir(dir) == 0);
}
