#define _POSIX_C_SOURCE 200809L
/* Host regression test. Link settings.c and memory_learning.c with --wrap=fopen,--wrap=fsync. */
#include "memory_learning.h"
#include "settings.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char config[320], alternate[340];
static enum { NORMAL, FAIL_OPEN, FAIL_SYNC, REPLACE_DURING_SYNC } event;
FILE *__real_fopen(const char *, const char *);
int __real_fsync(int);
FILE *__wrap_fopen(const char *path, const char *mode) {
    if (event == FAIL_OPEN && mode[0] == 'r' && !strcmp(path, config)) {
        event = NORMAL;
        errno = EIO;
        return NULL;
    }
    return __real_fopen(path, mode);
}
int __wrap_fsync(int fd) {
    if (event == FAIL_SYNC) { event = NORMAL; errno = ENOSPC; return -1; }
    if (event == REPLACE_DURING_SYNC) {
        event = NORMAL;
        assert(!rename(alternate, config));
    }
    return __real_fsync(fd);
}
void nx2_log(const char *fmt, ...) { (void)fmt; }

static void write_file(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    assert(f && fputs(text, f) >= 0 && !fclose(f));
}
static void expect_exact(const char *text) {
    FILE *f = fopen(config, "rb");
    char read[512];
    const size_t n = strlen(text);
    assert(f && n <= sizeof read && fread(read, 1, n, f) == n && !memcmp(read, text, n));
    assert(fgetc(f) == EOF && !ferror(f) && !fclose(f));
}
int main(void) {
    char dir[] = "/tmp/brerun-learning-io-XXXXXX", program[192], folder[256], previous[340];
    assert(mkdtemp(dir));
    snprintf(program, sizeof program, "%s/app.nro", dir);
    const uint64_t game = UINT64_C(0x0400000000001000);
    IzGameSettings settings = iz_default_game_settings(game, false);
    assert(iz_save_game_settings(program, game, false, &settings));
    assert(iz_game_data_path(program, game, folder, sizeof folder));
    snprintf(config, sizeof config, "%s/loader.cfg", folder);
    snprintf(alternate, sizeof alternate, "%s.incoming", config);
    snprintf(previous, sizeof previous, "%s.previous", config);
    const char *original = "# keep this line\nroom=1024\nlanguage=ru\ncustom=1\nreported_mib=auto\ndirect_learning=on 0 0 0\n";
    const char *changed = "# keep this line\nroom=1536\nlanguage=ru\ncustom=2\nreported_mib=auto\ndirect_learning=on 0 0 0\n";
    const IzLearnedMemory before = {.enabled=true}, after = {.enabled=true,.next=8992};
    write_file(config, original);
    for (int fault = FAIL_OPEN; fault <= REPLACE_DURING_SYNC; ++fault) {
        if (fault == REPLACE_DURING_SYNC) write_file(alternate, changed);
        assert(iz_learn_begin(program, game) == 0);
        iz_learn_report_seen(UINT64_C(8192) << 20);
        iz_learn_present_observable();
        event = fault;
        for (unsigned i = 0; i <= 100; ++i) iz_learn_sample(i, true, 1);
        assert(event == NORMAL);
        expect_exact(fault == REPLACE_DURING_SYNC ? changed : original);
    }
    // Recover a move interrupted between the FAT renames. Only learning may change.
    assert(!rename(config, previous));
    assert(iz_update_game_learning(program, game, &before, &after));
    char result[512];
    snprintf(result, sizeof result, "%s\ndirect_learning=on 8992 0 0\n", changed);
    expect_exact(result);
    assert(!iz_update_game_learning(program, game, &before, &after));
    expect_exact(result);
    write_file(config, "reported_mib=8192\ndirect_learning=on 8992 0 0\n");
    assert(iz_learn_begin(program, game) == 8192 && !iz_learn_stop());
    assert(!iz_update_game_learning(program, game, &after, &before));
    expect_exact("reported_mib=8192\ndirect_learning=on 8992 0 0\n");
    assert(!unlink(config) && !rmdir(folder) && !rmdir(dir));
}
