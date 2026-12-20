#include "layered/launch_observation.h"
#include "layered/launch_recovery.h"
#include <time.h>
#include <utime.h>
#include "layered/modsets.h"
#include "diagnostic_log.h"
#include <stdlib.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static bool fail_report_sync;
int __real_fsync(int fd);
int __wrap_fsync(int fd) {
    if (fail_report_sync) {
        fail_report_sync = false;
        errno = ENOSPC;
        return -1;
    }
    return __real_fsync(fd);
}

static void read_report(const char *path, char report[3072]) {
    FILE *f = fopen(path, "rb");
    assert(f);
    size_t n = fread(report, 1, 3071, f);
    assert(feof(f) && !ferror(f));
    report[n] = 0;
    assert(!fclose(f));
}

static int reports, answer;
static int64_t first, last;
static int fake_fault(char *text, size_t room, int64_t start, int64_t end) {
    assert(first == start && last == end);
    ++reports;
    snprintf(text,room,"error 2168-0006");
    return answer;
}

static void check_native(const char *data) {
    char slot[256], path[256], report[3072], note[256];
    char history[320], lines[3072];
    snprintf(history,sizeof history,"%s/layered-log.txt",data);
    snprintf(slot,sizeof slot,"%s/saves/slot-1",data);
    snprintf(path,sizeof path,"%s/" IZ_LAST_LAUNCH_LOG,data);
    const uint64_t game=UINT64_C(0x04008e001f098000), donor=UINT64_C(0x04009570209f8000);
    LfsGame g={.kind=2,.title=game,.attempt=3,.recovery_nonce=42,.saves=slot,.data=data};
    LfsPreview preview={.donor=donor,.sdsaves=true};
    IzLaunchObservation sample={.valid=true,.hen_process=66,.event={.process_id=247,.program_id=0x44}};
    const char *mods="Native request epoch 0000000000000111\nPrepared folder: bogus";
    for (unsigned k=0;k<4;k++) {
        g.kind=k==3 ? 1:2;
        assert(iz_write_launch_observation(&g,&preview,donor,k?&sample:NULL,k?&sample:NULL,
                                           "Launch status",mods,k!=1));
        read_report(path,report);
        const char *stamp=strstr(report,"\nNative request epoch ");
        assert(stamp);
        if (k!=2) {
            assert(!iz_native_startup_note(slot,game,3,42,donor,donor,time(NULL),fake_fault,note,sizeof note));
            continue;
        }
        assert(strstr(report,"Previous host") && !strstr(report,"Host sample: PID"));
        first=strtoll(stamp+strlen("\nNative request epoch "),NULL,16);
        assert(first>0 && first<=time(NULL));
        assert(!iz_native_startup_note(slot,game,3,42,donor,donor,first-1,fake_fault,note,sizeof note));
        assert(!iz_native_startup_note(slot,game,4,42,donor,donor,first+1,fake_fault,note,sizeof note));
        assert(!iz_native_startup_note(slot,game,3,43,donor,donor,first+1,fake_fault,note,sizeof note));
        assert(!iz_native_startup_note(slot,game,3,42,donor+1,donor+1,first+1,fake_fault,note,sizeof note));
        FILE *log=fopen(history,"w");
        assert(log && fputs("Earlier launch\n",log)>=0 && !fclose(log));
        assert(!iz_native_startup_note(slot,game,3,43,donor,donor,first+1,fake_fault,note,sizeof note));
        read_report(history,lines);
        assert(!strcmp(lines,"Earlier launch\n"));
        for (answer=-1;answer<=1;answer++) {
            last=first+(answer==0?20:120);
            assert(iz_native_startup_note(slot,game,3,42,donor,donor,answer==0?last:first+600,
                                          fake_fault,note,sizeof note));
            assert(strstr(note,answer<0?"unavailable":answer==0?"unconfirmed":"time match only"));
            assert((strstr(note,"2168-0006")!=NULL)==(answer>0));
        }
    }
    assert(reports==3);
    read_report(history,lines);
    assert(strstr(lines,"Earlier launch") && strstr(lines,"Return 0000000000000003 | donor 04009570209f8000"));
    assert(strstr(lines,"unavailable") && strstr(lines,"unconfirmed") && strstr(lines,"time match only"));
    assert(!unlink(history) && !symlink(path,history));
    // A process exit inside the handoff leaves only the prepared report.
    g.kind=2;
    assert(iz_write_launch_observation(&g,&preview,donor,NULL,NULL,IZ_LAUNCH_READY,mods,true));
    read_report(path,report);
    assert(strstr(report,"Game outcome unconfirmed") && !strstr(report,"Horizon accepted"));
    first=strtoll(strstr(report,"\nNative request epoch ")+strlen("\nNative request epoch "),NULL,16);
    assert(first>0 && first<=time(NULL));
    last=first+15;
    answer=1;
    assert(iz_native_startup_note(slot,game,3,42,donor,donor,last,fake_fault,note,sizeof note));
    assert(reports==4 && strstr(note,"time match only"));

    // Review an earlier confirmed recovery without relaunching the title.
    IzDiagnosticLog view={.text=strdup(report)};
    assert(!iz_review_native_startup(path,game,&view,last,fake_fault));
    iz_record_recovery(slot,game,3,42,donor,donor,true,IZ_RECOVERY_RESTORING,NULL);
    assert(!iz_review_native_startup(path,game,&view,last,fake_fault));
    iz_record_recovery(slot,game,3,42,donor,donor,true,IZ_RECOVERY_RESTORED,NULL);
    char receipt[300];
    snprintf(receipt,sizeof receipt,"%s/last-layered-recovery.txt",data);
    struct utimbuf times={.actime=last,.modtime=last};
    assert(!utime(receipt,&times));
    assert(!iz_review_native_startup(path,game+1,&view,last,fake_fault));
    assert(!iz_review_native_startup(path,game,&view,first-1,fake_fault));
    view.cropped=true;
    assert(!iz_review_native_startup(path,game,&view,last,fake_fault));
    view.cropped=false;
    const size_t last_digit = strlen("Attempt ") + 15;
    assert(view.text[last_digit]=='3');
    view.text[last_digit]='4';
    assert(!iz_review_native_startup(path,game,&view,last,fake_fault));
    view.text[last_digit]='3';
    assert(reports==4 && iz_review_native_startup(path,game,&view,last+300,fake_fault));
    assert(reports==5 && strstr(view.text,"time match only") && strstr(view.text,"2168-0006"));
    free(view.text);
    char unchanged[3072];
    read_report(path,unchanged);
    assert(!strcmp(unchanged,report));
    const uint64_t home=UINT64_C(0x010013c00e930000), program=UINT64_C(0x040013c00e930000);
    preview.donor=home;
    assert(iz_write_launch_observation(&g,&preview,program,NULL,NULL,IZ_LAUNCH_READY,mods,true));
    read_report(path,report);
    const char *epoch=strstr(report,"\nNative request epoch ");
    assert(epoch);
    first=strtoll(epoch+strlen("\nNative request epoch "),NULL,16);
    last=first+5;
    assert(iz_native_startup_note(slot,game,3,42,home,program,last,fake_fault,note,sizeof note));
    assert(!iz_native_startup_note(slot,game,3,42,program,program,last,fake_fault,note,sizeof note));
    assert(!iz_native_startup_note(slot,game,3,42,home,program+1,last,fake_fault,note,sizeof note));
    assert(!iz_native_program_pair(home,program+1) && !iz_native_program_pair(home,home));
    assert(!unlink(history));
}

int main(int argc, char **argv) {
    assert(argc == 3);
    assert(!chdir(argv[1]));
    check_native(argv[2]);
    char mods[IZ_MOD_REPORT_CAP], report[3072];
    const char *path = IZ_LAST_LAUNCH_LOG;
    FILE *f = fopen(path, "wb");
    assert(f && fputs("stale older launch", f) >= 0 && !fclose(f));
    const LfsGame game = {.home="library/Game.nxbrerun", .data=".", .saves="./saves/slot-3",
        .self_saves="./saves/slot-7", .attempt=0x22, .title=0x21};
    LfsPreview preview = {.donor=0x23,.sdsaves=true};
    iz_modsets_request_report(".", false, false, mods);
    assert(strstr(mods, "Story ★") && strstr(mods, "1. Texture\n  2. Text pack ★\n  3. Extras"));
    assert(!rename("profiles/selection.txt", "profiles/selection.txt.previous"));
    char fallback[IZ_MOD_REPORT_CAP];
    iz_modsets_request_report(".", false, false, fallback);
    assert(!strcmp(fallback, mods));
    f = fopen("profiles/selection.txt", "wb");
    assert(f);
    for (int i = 0; i < 300; ++i) fprintf(f, "Switched-set-%04d\n", i);
    assert(!fclose(f));
    assert(iz_write_launch_observation(&game,&preview,0x23,NULL,NULL,"Prepared.",mods,false));
    read_report(path, report);
    assert(strstr(report,"Game 0000000000000021") && strstr(report,"library/Game.nxbrerun"));
    assert(!strstr(report, "Donor startup user:"));
    LfsGame native = game;
    native.kind = 2;
    assert(iz_write_launch_observation(&native,&preview,0x23,NULL,NULL,"Prepared.",mods,false));
    read_report(path, report);
    assert(strstr(report, "Donor startup user: Startup user unknown"));
    assert(strstr(report,"game unknown, donor unknown") && !strstr(report,BR_LOGO_TIP));
    assert(!br_logo_risk(BR_LOGO_MANUAL, BR_LOGO_AUTO) && !br_logo_risk(BR_LOGO_AUTO, BR_LOGO_AUTO));
    assert(!br_logo_risk(BR_LOGO_UNKNOWN, BR_LOGO_MANUAL) && br_logo_policy(255)==BR_LOGO_UNKNOWN);
    preview.game_logo = BR_LOGO_AUTO;
    preview.startup_user = (LfsStartupUser){.read=1,.mode=1,.logo=BR_LOGO_MANUAL};
    assert(iz_write_launch_observation(&native,&preview,0x23,NULL,NULL,"Prepared.",mods,false));
    read_report(path, report);
    assert(strstr(report,BR_LOGO_TIP) && strstr(report,"game automatic, donor manual"));
    assert(strstr(report, "Donor startup user: User required. Profile selection by Horizon is unconfirmed."));
    assert(strstr(report,"Requested slot: slot-3") && strstr(report,"Story ★") && !strstr(report,"Switched"));
    iz_modsets_request_report(".", false, false, mods);
    assert(strstr(mods,"(last wins): 300") && strstr(mods,"Additional sets: ") && strlen(mods)<sizeof mods);
    preview.self=true;
    preview.sdsaves=false;
    assert(iz_write_launch_observation(&game,&preview,0x21,NULL,NULL,"Prepared.",mods,false));
    read_report(path, report);
    assert(strstr(report,"own-game slot exchange") && strstr(report,"Requested slot: slot-7"));
    iz_modsets_request_report(".", true, false, mods);
    assert(strstr(mods,"skipped") && !strstr(mods,"set-"));
    f = fopen("profiles/selection.txt","wb");
    assert(f && fputs("bad/path\n",f)>=0 && !fclose(f));
    iz_modsets_request_report(".", false, false, mods);
    assert(strstr(mods,"unavailable") && !strstr(mods,"bad/path"));
    assert(!unlink("profiles/selection.txt") && !unlink("profiles/selection.txt.previous"));
    iz_modsets_request_report(".", false, true, mods);
    assert(strstr(mods,"No selected RomFS sets"));
    const LfsPreview unresolved={0};
    assert(iz_write_launch_observation(&game,&unresolved,0,NULL,NULL,"No launch request sent.",mods,false));
    read_report(path, report);
    assert(strstr(report,"No launch request sent.") && strstr(report,"Account saves: undetermined"));
    assert(!strstr(report,"Prepared.") && !strstr(report,"Switched"));
    preview = (LfsPreview){.donor=0x23,.sdsaves=true};
    IzLaunchObservation base={.hen_process=99, .protocol=14, .valid=true,
        .event={.process_id=3,.observed=7,.resumed=6,.published=2}};
    IzLaunchObservation now=base;
    now.event.process_id=11; now.event.program_id=0x23; ++now.event.observed;
    ++now.event.resumed; ++now.event.published;
    assert(iz_write_launch_observation(&game,&preview,0x23,&base,NULL,"Prepared to request launch.",mods,true));
    fail_report_sync = true;
    assert(!iz_write_launch_observation(&game,&preview,0x23,&base,NULL,"Horizon declined the launch request.",mods,false));
    assert(!fail_report_sync);
    IzDiagnosticLog leftover = {0};
    const char *failure = NULL;
    char reopened[320];
    assert(iz_read_last_launch_log(path,&leftover,&failure));
    assert(strstr(leftover.text,"Prepared to request launch.") && !strstr(leftover.text,"Horizon declined"));
    bool attached = iz_observe_return(leftover.text,game.title,23,&now,reopened,sizeof reopened);
    if (attached && strstr(reopened,"published RomFS")) fprintf(stderr,"Unrelated launch attached after refused report write failed:\n%s",reopened);
    assert(!attached && strstr(leftover.text,"Game outcome unconfirmed"));
    assert(strstr(leftover.text,"Post-session copy: confirm play and closure"));
    free(leftover.text);

    char note[320], name[IZ_LOG_EXPORT_NAME_CAP];
    read_report(path, report);
    // A v1 report could contain a valid pre-request baseline without a new PID.
    static const char legacy[] = "Host baseline v1 0000000000000022 0000000000000021 0000000000000023 "
        "0000000000000063 0000000000000003 0000000e 00000007 00000006 00000002\n";
    assert(strlen(report) + sizeof legacy <= sizeof report);
    strcat(report, legacy);
    assert(!iz_observe_return(report,game.title,23,&now,note,sizeof note));
    assert(iz_write_launch_observation(&game,&preview,0x23,&base,&base,"Horizon accepted the launch request.",mods,true));
    read_report(path, report);
    assert(!iz_observe_return(report,game.title,23,&now,note,sizeof note));

    IzLaunchObservation pending = now;
    pending.event.resumed = base.event.resumed;
    pending.event.published = base.event.published;
    assert(iz_write_launch_observation(&game,&preview,0x23,&base,&pending,"Horizon accepted the launch request.",mods,true));
    read_report(path, report);
    assert(strstr(report,"Host baseline v2") && strstr(report,"Completion of startup is unconfirmed"));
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
    now.event.process_id++;
    assert(iz_observe_return(report,game.title,23,&now,note,sizeof note) && strstr(note,"no single"));
    now.event.process_id--;
    now.event.observed++;
    assert(iz_observe_return(report,game.title,23,&now,note,sizeof note) && strstr(note,"no single"));
    now.event.observed--; now.hen_process++;
    assert(iz_observe_return(report,game.title,23,&now,note,sizeof note) && strstr(note,"no single"));
    now.hen_process--; now.protocol++;
    assert(iz_observe_return(report,game.title,23,&now,note,sizeof note) && strstr(note,"no single"));
    now.protocol--; now.event.overlay_result=8;
    assert(iz_observe_return(report,game.title,23,&now,note,sizeof note) && strstr(note,"RomFS error"));
    assert(iz_write_launch_observation(&game,&preview,0x23,&base,&now,"Final.",mods,true));
    read_report(path,report);
    assert(!iz_observe_return(report,game.title,23,&now,note,sizeof note));
    now.event.overlay_result = 0;
    // A neighbouring launch of this same Program ID can advance every host
    // counter even when Horizon declined BreRun's own request.
    assert(iz_write_launch_observation(&game,&preview,0x23,&base,&now,
        "Horizon declined the launch request.",mods,false));
    read_report(path,report);
    assert(strstr(report,"Horizon declined") && !strstr(report,"published RomFS") &&
           !strstr(report,"Host sample: PID") && !strstr(report,"Host baseline"));
    assert(!iz_observe_return(report,game.title,23,&now,note,sizeof note));
    // Recreate the bytes written by the old reporter when a neighbouring process resumed.
    const char *release_mod = "Selected sets in priority order (last wins): 1\n  1. Horizon declined the launch request.";
    const char *requests[] = {"Horizon declined the launch request.", "Horizon accepted the launch request."};
    for (int accepted = 0; accepted <= 1; ++accepted) {
        assert(iz_write_launch_observation(&game,&preview,0x23,&base,&now,requests[accepted],release_mod,true));
        read_report(path, report);
        assert(strstr(report,"Host sample: PID 11") && strstr(report,"The host published RomFS"));
        view = (IzDiagnosticLog){0};
        assert(iz_read_last_launch_log(path,&view,&why));
        assert(strstr(view.text,"  1. Horizon declined the launch request.\n"));
        assert(strstr(view.text, accepted ? "\nHorizon accepted the launch request.\n" :
                                          "\nHorizon declined the launch request.\n"));
        if (!accepted) {
            assert(view.text[strlen(view.text)-1] == '\n');
            size_t lines = 0, longest = 0, width = 0;
            for (const char *c = view.text; *c; ++c) {
                if (*c == '\n') { ++lines; if (width > longest) longest = width; width = 0; }
                else ++width;
            }
            assert(lines == view.lines && longest == view.longest_line);
        }
        assert((strstr(view.text,"Host sample: PID 11") != NULL) == accepted);
        assert((strstr(view.text,"The host published RomFS") != NULL) == accepted);
        assert(iz_export_diagnostic_view(&view,"exports","Fixture","Last launch",name));
        snprintf(exported,sizeof exported,"exports/%s",name);
        read_report(exported,shown);
        assert(!strcmp(shown,view.text));
        read_report(path,shown);
        assert(!strcmp(shown,report));
        if (accepted) assert(!strcmp(view.text,report));
        free(view.text);
    }
    assert(iz_write_launch_observation(&game,&preview,0x23,&base,NULL,"Declined.",mods,false));
    read_report(path,report);
    assert(!iz_observe_return(report,game.title,23,&now,note,sizeof note));
    assert(!iz_observe_return("Legacy report",game.title,23,&now,note,sizeof note));
    assert(!iz_observe_return("\nHost baseline v2 0",game.title,23,&now,note,sizeof note));
    now.event.program_id=0x25; now.event.overlay_result=0;
    assert(iz_write_launch_observation(&game,&unresolved,0,NULL,NULL,"No launch request sent.",mods,false));
}
