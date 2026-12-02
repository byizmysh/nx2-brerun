#include "layered/launch_observation.h"
#include "layered/modsets.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static void read_report(const char *path, char report[3072]) {
    FILE *f = fopen(path, "rb");
    assert(f);
    size_t n = fread(report, 1, 3071, f);
    assert(feof(f) && !ferror(f));
    report[n] = 0;
    assert(!fclose(f));
}

int main(int argc, char **argv) {
    assert(argc == 2);
    assert(!chdir(argv[1]));
    char mods[IZ_MOD_REPORT_CAP], report[3072];
    const char *path = IZ_LAST_LAUNCH_LOG;
    FILE *f = fopen(path, "wb");
    assert(f && fputs("stale older launch", f) >= 0 && !fclose(f));
    const LfsGame game = {.home="library/Game.nxbrerun", .data=".", .saves="./save-lfs-3",
        .self_saves="./save-lfs-7", .attempt=0x22, .title=0x21};
    LfsPreview preview = {.donor=0x23,.sdsaves=true};
    iz_modsets_request_report(".", false, false, mods);
    assert(strstr(mods, "История") && strstr(mods, "1. Texture\n  2. Перевод\n  3. Extras"));
    assert(!rename("modsets.enabled", "modsets.enabled.previous"));
    char fallback[IZ_MOD_REPORT_CAP];
    iz_modsets_request_report(".", false, false, fallback);
    assert(!strcmp(fallback, mods));
    f = fopen("modsets.enabled", "wb");
    assert(f);
    for (int i = 0; i < 300; ++i) fprintf(f, "Switched-set-%04d\n", i);
    assert(!fclose(f));
    assert(iz_write_launch_observation(&game,&preview,0x23,NULL,NULL,"Prepared.",mods));
    read_report(path, report);
    assert(strstr(report,"Game 0000000000000021") && strstr(report,"library/Game.nxbrerun"));
    assert(strstr(report,"Requested slot: save-lfs-3") && strstr(report,"История") && !strstr(report,"Switched"));
    iz_modsets_request_report(".", false, false, mods);
    assert(strstr(mods,"(last wins): 300") && strstr(mods,"Additional sets: ") && strlen(mods)<sizeof mods);
    preview.self=true;
    preview.sdsaves=false;
    assert(iz_write_launch_observation(&game,&preview,0x21,NULL,NULL,"Prepared.",mods));
    read_report(path, report);
    assert(strstr(report,"own-game slot exchange") && strstr(report,"Requested slot: save-lfs-7"));
    iz_modsets_request_report(".", true, false, mods);
    assert(strstr(mods,"skipped") && !strstr(mods,"set-"));
    f = fopen("modsets.enabled","wb");
    assert(f && fputs("bad/path\n",f)>=0 && !fclose(f));
    iz_modsets_request_report(".", false, false, mods);
    assert(strstr(mods,"unavailable") && !strstr(mods,"bad/path"));
    assert(!unlink("modsets.enabled") && !unlink("modsets.enabled.previous"));
    iz_modsets_request_report(".", false, true, mods);
    assert(strstr(mods,"Fallback mods/"));
    const LfsPreview unresolved={0};
    assert(iz_write_launch_observation(&game,&unresolved,0,NULL,NULL,"No launch request sent.",mods));
    read_report(path, report);
    assert(strstr(report,"No launch request sent.") && strstr(report,"Account saves: undetermined"));
    assert(!strstr(report,"Prepared.") && !strstr(report,"Switched"));
}
