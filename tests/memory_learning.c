#define _POSIX_C_SOURCE 200809L
#include "memory_learning.h"
#include "settings.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

void nx2_log(const char *format, ...) {(void)format;}

static void stuck(unsigned count) {
    for (unsigned i = 0; i < count; ++i) iz_learn_sample(i, true, 0x10);
}
static void seen(unsigned mib) {
    iz_learn_report_seen((uint64_t)mib << 20);
    iz_learn_present_observable();
}
static void progress(void) {
    for (unsigned i = 0; i < 80; ++i) iz_learn_presented();
    iz_learn_poll();
}

int main(void) {
    char dir[] = "/tmp/brerun-learning-XXXXXX", self[160], cfg[192], game[160];
    assert(mkdtemp(dir));
    snprintf(self, sizeof self, "%s/nx2-brerun.nro", dir);
    const uint64_t id = IZ_OCARINA_TITLE_ID;
    assert(iz_game_data_path(self, id, game, sizeof game));
    snprintf(cfg, sizeof cfg, "%s/loader.cfg", game);
    const IzGameSettings defaults = iz_load_game_settings(self, id, false);
    assert(!defaults.learned.enabled && !iz_learn_begin(self, id));
    seen(8000); stuck(200);
    assert(access(cfg, F_OK) != 0);

    IzGameSettings game_settings = defaults;
    game_settings.learned.enabled = true;
    assert(iz_save_game_settings(self, id, false, &game_settings));
    assert(!iz_learn_begin(self, id));
    /* No frames, no memory query, missing samples, executing other code, or a changing PC cannot train. */
    stuck(120);
    iz_learn_report_seen(UINT64_C(8000) << 20);
    stuck(120);
    assert(!iz_game_learned_memory(self, id).next);
    iz_learn_present_observable();
    for (unsigned i = 0; i < 240; ++i) iz_learn_sample(i, true, i % 2);
    assert(!iz_game_learned_memory(self, id).next);
    for (unsigned i = 0; i < 240; ++i) iz_learn_sample(i, i % 90 != 0, 0x10);
    assert(!iz_game_learned_memory(self, id).next);
    for (unsigned i = 0; i < 240; i += 2) iz_learn_sample(i, true, 0x10);
    assert(!iz_game_learned_memory(self, id).next);
    iz_learn_presented();
    stuck(120);
    assert(!iz_game_learned_memory(self, id).next);

    assert(!iz_learn_begin(self, id));
    seen(8448); stuck(100);
    assert(!iz_game_learned_memory(self, id).next);
    iz_learn_sample(100, true, 0x10);
    assert(iz_game_learned_memory(self, id).next == 8992);
    progress(); /* Long legitimate startup recovered on the original automatic value. */
    assert(!iz_game_learned_memory(self, id).next);

    assert(!iz_learn_begin(self, id)); seen(8448); stuck(110);
    assert(iz_learn_begin(self, id) == 8992); seen(8992); progress();
    assert(iz_game_learned_memory(self, id).good_mask == 1);
    assert(iz_learn_begin(self, id) == 8992); seen(8992); stuck(110);
    assert(iz_learn_begin(self, id) == 9600);
    iz_learn_physical_refusal(); iz_learn_poll(); /* Includes Native NVN with no visible frames. */
    IzLearnedMemory s = iz_game_learned_memory(self, id);
    assert(s.next == 8992 && s.good_mask == 1 && s.blocked == 9600);
    assert(iz_learn_begin(self, id) == 8992); seen(8992); stuck(101);
    assert(iz_game_learned_memory(self, id).next == 8992); /* No failed retries. */
    iz_learn_physical_refusal(); iz_learn_poll();
    s = iz_game_learned_memory(self, id);
    assert(!s.next && !s.good_mask && s.blocked == 8992);

    assert(iz_save_game_settings(self, id, false, &game_settings)); /* Y / forget. */
    assert(!iz_learn_begin(self, id)); seen(8000);
    game_settings.reported_mib = 8192; /* An explicit edit wins over a stale event. */
    assert(iz_save_game_settings(self, id, false, &game_settings));
    stuck(110);
    assert(iz_game_reported_mib(self, id) == 8192 && !iz_game_learned_memory(self, id).next);
    assert(!iz_learn_stop());
    assert(iz_save_game_settings(self, id, false, &defaults));
    assert(!iz_game_learned_memory(self, id).enabled);
    assert(unlink(cfg) == 0 && rmdir(game) == 0 && rmdir(dir) == 0);
}
