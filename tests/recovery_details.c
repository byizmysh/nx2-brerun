#include <stdint.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <assert.h>
typedef uint64_t u64;
enum { BR_RECORD_ACTIVE=1, BR_RECORD_PREVIOUS=2, BR_RECORD_LAYERED=4, BR_RECORD_OLD=8, IZ_EXTERNAL_LFS_BUSY=-2 };
typedef struct {
    int save_started, journal_source, kept, sdsaves, saves, content_restored;
    u64 folder, donor, report_program, report_donor, report_game, report_nonce;
} BrLaunchState;
static BrLaunchState state;
static const char *external;
static int records, reads, ok;
static bool files, parts, language;
static u64 active;
static int launch_recorded(void) { return records; }
static const char *lfs_external_recovery_notice(void) { return external; }
static int iz_return_pending(void) { return files; }
static int iz_split_pending(void) { return parts; }
static int lfs_language_pending(void) { return language; }
static int state_read(BrLaunchState *s) { ++reads; *s=state; return ok; }
static u64 iz_other_running_program(void) { return active; }
static u64 folder_of(u64 id) { return id & ~UINT64_C(0xfff); }
#include "layered/recovery_details.inc"

int main(void) {
    char report[1280];
    assert(!lfs_recovery_details(NULL, 0));
    assert(!lfs_recovery_details(report, 8));
    assert(lfs_recovery_details(report,sizeof report) && strstr(report,"No record"));
    parts=language=true;
    assert(lfs_recovery_details(report,sizeof report) && strstr(report,"Split files    Pending") && strstr(report,"Language    Pending"));
    external="Another launcher owns recovery.";
    records=IZ_EXTERNAL_LFS_BUSY;
    assert(lfs_recovery_details(report,sizeof report) && strstr(report,external) && !reads);
    external=NULL;
    records=-1;
    assert(lfs_recovery_details(report,sizeof report) && strstr(report,"conflict") && !reads);
    records=BR_RECORD_ACTIVE;
    files=true;
    assert(lfs_recovery_details(report,sizeof report) && strstr(report,"both pending") && !reads);
    files=parts=language=false;
    assert(lfs_recovery_details(report,sizeof report) && strstr(report,"unreadable") && reads==1);
    ok=1;state=(BrLaunchState){.folder=0xAB000,.sdsaves=1,.kept=1,.journal_source=BR_RECORD_PREVIOUS};
    assert(lfs_recovery_details(report,sizeof report) && strstr(report,"changed"));
    records=BR_RECORD_PREVIOUS;
    assert(lfs_recovery_details(report,sizeof report) && strstr(report,"Previous copy") &&
           strstr(report,"Direct to SD") && strstr(report,"AB000") && strstr(report,"retry"));
    state.sdsaves=0;state.saves=1;state.report_nonce=1;state.report_game=0xABC123;
    state.report_donor=0x123000;active=0x123800;
    assert(lfs_recovery_details(report,sizeof report) && strstr(report,"still open") &&
           strstr(report,"ABC123") && strstr(report,"Donor save exchange"));
    state.save_started=1;
    assert(lfs_recovery_details(report,sizeof report) && strstr(report,"Owner    BreRun") &&
           strstr(report,"Keep both copies"));
    state.content_restored=1;
    assert(lfs_recovery_details(report,sizeof report) && strstr(report,"Final recovery still pending"));
    puts("PASS recovery details, donor activity, competing records and bounded output");
}
