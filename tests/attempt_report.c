#include "layered/launch_observation.h"
#include "layered/modsets.h"
#include "diagnostic_log.h"
#include <stdlib.h>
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
    assert(iz_write_launch_observation(&game,&preview,0x23,NULL,NULL,"Prepared.",mods,false));
    read_report(path, report);
    assert(strstr(report,"Game 0000000000000021") && strstr(report,"library/Game.nxbrerun"));
    assert(strstr(report,"Requested slot: save-lfs-3") && strstr(report,"История") && !strstr(report,"Switched"));
    iz_modsets_request_report(".", false, false, mods);
    assert(strstr(mods,"(last wins): 300") && strstr(mods,"Additional sets: ") && strlen(mods)<sizeof mods);
    preview.self=true;
    preview.sdsaves=false;
    assert(iz_write_launch_observation(&game,&preview,0x21,NULL,NULL,"Prepared.",mods,false));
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
    assert(iz_write_launch_observation(&game,&unresolved,0,NULL,NULL,"No launch request sent.",mods,false));
    read_report(path, report);
    assert(strstr(report,"No launch request sent.") && strstr(report,"Account saves: undetermined"));
    assert(!strstr(report,"Prepared.") && !strstr(report,"Switched"));
    IzLaunchObservation base={.hen_process=99, .protocol=14, .valid=true,
        .event={.process_id=3,.observed=7,.resumed=6,.published=2}};
    IzLaunchObservation now=base;
    now.event.process_id=11; now.event.program_id=0x23; ++now.event.observed;
    ++now.event.resumed; ++now.event.published;
    assert(iz_write_launch_observation(&game,&preview,0x23,&base,NULL,"Prepared.",mods,true));
    read_report(path, report);
    char note[320], name[IZ_LOG_EXPORT_NAME_CAP];
    assert(!iz_observe_return(report,0x55,23,&now,note,sizeof note));
    assert(iz_observe_return(report,game.title,23,&now,note,sizeof note) && strstr(note,"published RomFS"));
    IzDiagnosticLog view={0};
    const char *why=NULL;
    assert(iz_read_diagnostic_log(path,&view,&why) && iz_append_diagnostic_note(&view,note));
    assert(iz_export_diagnostic_view(&view,"exports","Fixture","Last launch",name));
    char exported[512]; snprintf(exported,sizeof exported,"exports/%s",name);
    char shown[3072]; read_report(exported, shown);
    assert(!strcmp(shown,view.text) && strstr(shown,"On return: PID 11") && !strstr(report,"On return:"));
    free(view.text);
    assert(iz_observe_return(report,game.title,11,&now,note,sizeof note) && strstr(note,"no single"));
    now.event.observed++;
    assert(iz_observe_return(report,game.title,23,&now,note,sizeof note) && strstr(note,"no single"));
    now.event.observed--; now.hen_process++;
    assert(iz_observe_return(report,game.title,23,&now,note,sizeof note) && strstr(note,"no single"));
    now.hen_process--; now.event.overlay_result=8;
    assert(iz_observe_return(report,game.title,23,&now,note,sizeof note) && strstr(note,"RomFS error"));
    assert(iz_write_launch_observation(&game,&preview,0x23,&base,&now,"Final.",mods,true));
    read_report(path,report);
    assert(!iz_observe_return(report,game.title,23,&now,note,sizeof note));
    assert(iz_write_launch_observation(&game,&preview,0x23,&base,NULL,"Declined.",mods,false));
    read_report(path,report);
    assert(!iz_observe_return(report,game.title,23,&now,note,sizeof note));
    assert(!iz_observe_return("Legacy report",game.title,23,&now,note,sizeof note));
    assert(!iz_observe_return("\nHost baseline v1 0",game.title,23,&now,note,sizeof note));
    now.event.program_id=0x25; now.event.overlay_result=0;
    assert(iz_write_launch_observation(&game,&unresolved,0,NULL,NULL,"No launch request sent.",mods,false));
}
