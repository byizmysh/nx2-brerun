#define _POSIX_C_SOURCE 200809L
#include "memory_learning.h"
#include "settings.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "memory_fixture.h"
#include <string.h>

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

static void test_map_windows(const char *self, uint64_t id) {
    char report[512];
    assert(!iz_map_pending());
    iz_map_result(0,4096,0);
    assert(!iz_map_sample(report,sizeof report,0,0));
    iz_map_result(IZ_MAP_LIMIT,8192,0);
    iz_map_result(IZ_MAP_LIMIT,8192,2);
    assert(iz_map_pending() && iz_map_allows_trim());
    assert(!iz_map_sample(report,140,1,0)); // Truncation leaves counters available.
    const size_t n = iz_map_sample(report,sizeof report,1,0);
    assert(n && n==strlen(report));
    assert(strstr(report,"limit=2 oom=0 other=0") && strstr(report,"pending=1 age=1 ms"));
    iz_map_result(0,4096,1099);
    assert(!iz_map_pending());
    assert(!iz_map_sample(report,sizeof report,2,0));
    assert(iz_map_sample(report,sizeof report,5001,0));
    assert(strstr(report,"resumed=1 first=4 KiB after 1099 us longest=1099 us pending=0"));
    assert(!iz_map_sample(report,sizeof report,5002,1));
    iz_map_result(IZ_MAP_LIMIT,16384,6000000);
    iz_map_result(0,4096,5999000); // Stale completion from another thread.
    assert(iz_map_pending());
    iz_map_result(IZ_MAP_MEMORY,16384,6001000);
    assert(!iz_map_allows_trim());
    iz_map_result(0,8192,6077000);
    iz_map_result(0,8192,6077002);
    assert(iz_map_sample(report,sizeof report,6078,1));
    assert(strstr(report,"limit=3 oom=1 other=0"));
    assert(strstr(report,"resumed=2 first=4 KiB after 1099 us longest=77000 us pending=0"));
    iz_map_result(IZ_MAP_LIMIT,4096,7000000);
    assert(iz_map_sample(report,sizeof report,9000,1));
    assert(strstr(report,"pending=1 age=2000 ms"));
    assert(!iz_learn_begin(self,id) && !iz_map_pending());
    assert(!iz_map_sample(report,sizeof report,10000,1));
}

int main(void) {
    char line[192];
    assert(!iz_map_sample(line, sizeof line, 0, 0));
    for (unsigned i=0; i<2173; i++) iz_map_refusal(0x10801, i==2 ? 0x18b8000 : 4096);
    assert(!iz_map_sample(line, 12, 10, 0));
    const size_t length = iz_map_sample(line, sizeof line, 10, 0);
    assert(length && length == strlen(line));
    assert(strstr(line,"2173 calls refused including retries") && strstr(line,"25312 KiB"));
    assert(strstr(line,"limit=2173 oom=0 other=0"));
    iz_map_refusal(0,4096);
    iz_learn_physical_refusal(); // SetHeapSize does not affect the map counter.
    assert(!iz_map_sample(line, sizeof line, 6000, 0));
    iz_map_refusal(0xd001, 4096);
    assert(!iz_map_sample(line, sizeof line, 100, 0));
    assert(iz_map_sample(line, sizeof line, 5010, 0) && strstr(line,"2174 calls"));
    iz_map_refusal(0xce01, 4096);
    assert(iz_map_sample(line, sizeof line, 5020, 1) && strstr(line,"2175 calls"));
    assert(strstr(line,"limit=2173 oom=1 other=1"));
    assert(!iz_map_sample(line, sizeof line, 5020, 1));
    char dir[] = "/tmp/brerun-learning-XXXXXX", self[160], cfg[192], game[160];
    assert(mkdtemp(dir));
    snprintf(self, sizeof self, "%s/nx2-brerun.nro", dir);
    const uint64_t id = IZ_OCARINA_TITLE_ID;
    assert(iz_game_data_path(self, id, game, sizeof game));
    snprintf(cfg, sizeof cfg, "%s/loader.cfg", game);
    const IzGameSettings defaults = iz_load_game_settings(self, id, false);
    assert(!defaults.learned.enabled && !iz_learn_begin(self, id));
    assert(!iz_map_sample(line, sizeof line, 6000, 1));
    test_map_windows(self, id);
    seen(8000); stuck(200);
    assert(access(cfg, F_OK) != 0);

    IzGameSettings game_settings = defaults;
    game_settings.learned.enabled = true;
    assert(iz_save_game_settings(self, id, false, &game_settings));
    assert(!iz_learn_begin(self, id));
    seen(8448); iz_map_refusal(0x10801, 4096); stuck(150);
    assert(!iz_game_learned_memory(self, id).next && !iz_game_learned_memory(self, id).blocked);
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
    remove_memory_fixture(dir, game, cfg);
}
