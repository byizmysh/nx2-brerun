// The mock SDK exposes only read-only console save access. Stage, slot
// selection, SD copying, byte comparisons, flushing and rename are real.
#define main audit_main
#include "save_audit_host.c"
#undef main
#include "home_save.h"
#include "settings.h"
#include "game_layout.h"
#include "layered/bridge.h"
#include <sys/statvfs.h>

#define KAI "sdmc:/switch/nx2-brerun"
#define APP KAI "/nx2-brerun.nro"
#define DATA KAI "/contents/0400001234567000"
#define SLOT DATA "/saves/slot-3"
#define UID "/0000000000000054000000000000002a"
static BrHomeSave job;
static IzSaveHistoryGame game={.title=UINT64_C(0x0400001234567000)};
static bool recovery, short_dir, out_of_space, change_owner, tamper, cancel_copy, late_lock;
static bool race, interrupted, final_flush, folder_race, stop_batch;
int lfs_in_place(void) {
    if (interrupted && atomic_load(&job.phase)==BR_HOME_COMMIT) _Exit(71);
    if (folder_race && atomic_load(&job.phase)==BR_HOME_COMMIT) {
        folder_race=false;
        assert(!mkdir(SLOT,0700));
        put(SLOT "/keep","other writer");
    }
    if (final_flush && atomic_load(&job.phase)==BR_HOME_COMMIT) fail_flush=1;
    if (stop_batch && atomic_load(&job.done)==1) return 1;
    return recovery || (late_lock && atomic_load(&job.phase)==BR_HOME_COMMIT);
}
int lfs_language_pending(void) { return 0; }
int __real_statvfs(const char *,struct statvfs *);
int __wrap_statvfs(const char *path,struct statvfs *s) {
    int code=__real_statvfs(path,s);
    if (!code && out_of_space) s->f_bavail=0;
    return code;
}
Result fsDirGetEntryCount(FsDir *d,s64 *n) {
    *n=(s64)d->count+short_dir;
    unsigned phase=atomic_load(&job.phase);
    if (cancel_copy && phase==BR_HOME_COPY) atomic_store(&job.stop,true);
    if (change_owner && phase==BR_HOME_COPY) roster[0].save_data_id=700;
    if (tamper && phase==BR_HOME_VERIFY) put("donor-0/nested/state","damage");
    if (race && phase==BR_HOME_VERIFY) {
        race=false;
        assert(!mkdir(SLOT,0700));put(SLOT "/occupied","old");
    }
    if (interrupted && phase==BR_HOME_VERIFY) _Exit(71);
    return 0;
}
static void same(const char *name,const char *what) {
    char buf[64]={0}; FILE *file=fopen(name,"rb"); if (!file) perror(name); assert(file);
    assert(fread(buf,1,sizeof buf,file)==strlen(what) && !strcmp(buf,what)); assert(!fclose(file));
}
static IzSaveBackupResult run(void) {
    atomic_store(&job.stop,false);
    return br_home_import(APP,game,&job);
}
static void refused(void) {
    assert(run()==IZ_SAVE_BACKUP_ERROR && !job.slot && job.error);
    assert(access(SLOT,F_OK) && errno==ENOENT);
    assert(iz_save_metadata_begin()); iz_save_metadata_end();
}
static void source(void) {
    roster_count=3;
    roster[0]=(FsSaveDataInfo){.application_id=game.title,.save_data_id=100,.save_data_space_id=1,
        .save_data_type=1,.uid={{42,84}}};
    roster[1]=(FsSaveDataInfo){.application_id=game.title,.save_data_id=200,.save_data_space_id=1,.save_data_type=3};
    roster[2]=(FsSaveDataInfo){.application_id=game.title+0x800,.save_data_id=300,.save_data_space_id=1,.save_data_type=1,.uid={{42,84}}};
}
static void check_sources(void) {
    same("donor-0/nested/state","player");
    same("donor-1/state","shared");
    same("donor-2/state","different edition");
}
#include "folder_save.inc"
#include "batch_save.inc"
#include "external_save.inc"
int main(int argc,char **argv) {
    if (argc>1 && !strcmp(argv[1],"external")) { external_tests(); return 0; }
    if (argc>1 && !strcmp(argv[1],"batch")) { batch_tests(); return 0; }
    if (argc>1 && !strncmp(argv[1],"folder",6)) {
        folder_tests(!strcmp(argv[1],"folder-cut"),!strcmp(argv[1],"folder-resume"));
        return 0;
    }
    if (argc>1 && !strcmp(argv[1],"resume")) {
        source();
        assert(access(SLOT,F_OK) && run()==IZ_SAVE_BACKUP_DONE && job.slot==3);
        check_sources();
        same(SLOT UID "/nested/state","player");
        puts("PASS interrupted private folder stays outside active slots, retry verified");
        return 0;
    }
    assert(!mkdir("sdmc:",0700));
    assert(!mkdir("donor-0",0700) && !mkdir("donor-0/nested",0700) && !mkdir("donor-0/empty",0700));
    assert(!mkdir("donor-1",0700) && !mkdir("donor-2",0700));
    put("donor-0/nested/state","player");put("donor-0/zero","");put("donor-1/state","shared");put("donor-2/state","different edition");
    source();
    if (argc>1) { interrupted=true;run();return 5; }
    assert(iz_app_data_prepare(APP) && iz_game_layout_prepare(DATA));
    assert(iz_save_history_active_slot(APP,DATA,game)==2);
    assert(!mkdir(DATA "/saves/direct/slot-1",0700));
    put(DATA "/saves/direct/slot-1/state","keep direct");
    assert(!mkdir(DATA "/backups/slot-4",0700));
    put(DATA "/backups/slot-4/state","keep snapshot");
    recovery=true; refused(); assert(!readonly_opens); recovery=false;
    assert(iz_save_metadata_begin());
    assert(run()==IZ_SAVE_BACKUP_ERROR);iz_save_metadata_end();
    roster_count=0;assert(run()==IZ_SAVE_BACKUP_EMPTY && !job.slot); source();
    roster[2]=roster[0];refused();source();
    roster[1].save_data_id=roster[0].save_data_id;refused();source();
    roster[0].save_data_index=1;refused();source();
    fail_open=1;refused();fail_open=0;
    short_dir=true;refused();short_dir=false;
    fail_read=1;refused();fail_read=0;
    out_of_space=true;refused();out_of_space=false;
    fail_flush=1;refused();fail_flush=0;
    cancel_copy=true;refused();cancel_copy=false;
    change_owner=true;refused();change_owner=false;source();
    tamper=true;refused();tamper=false;put("donor-0/nested/state","player");
    late_lock=true;refused();late_lock=false;
    put("donor-0/wrong:name","bad");refused();assert(!unlink("donor-0/wrong:name"));
    race=true;assert(run()==IZ_SAVE_BACKUP_ERROR && !job.slot);same(SLOT "/occupied","old");
    assert(!unlink(SLOT "/occupied") && !rmdir(SLOT));
    check_sources();
    reversed=1;
    IzSaveBackupResult result=run();
    if (result!=IZ_SAVE_BACKUP_DONE) fprintf(stderr,"unexpected: %s\n",job.error);
    assert(result==IZ_SAVE_BACKUP_DONE && job.slot==3 && job.accounts==1 && job.device);
    same(SLOT UID "/nested/state","player"); same(SLOT "/device/state","shared");
    same(SLOT UID "/zero","");assert(!access(SLOT UID "/empty",F_OK));
    assert(!access(DATA "/backups/slot-4/state",F_OK));
    same(DATA "/saves/direct/slot-1/state","keep direct");
    IzSaveHistory list={0};
    IzSaveProfiles profiles={0};
    char roots[IZ_HISTORY_ROOTS][IZ_HISTORY_PATH], entry[IZ_HISTORY_PATH];
    size_t count=0;
    assert(iz_save_history_roots(APP,game.title,false,roots,&count));
    assert(iz_save_history_list(roots,count,3,&list) && list.count==1);
    assert(iz_save_history_path(&list,0,entry) && !strcmp(entry,SLOT));
    assert(iz_save_history_profiles(entry,&profiles) && profiles.count==2);
    iz_save_profiles_free(&profiles);
    iz_save_history_free(&list);
    assert(iz_save_history_active_slot(APP,DATA,game)==2);
    final_flush=true;
    assert(run()==IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED && job.slot==5);
    final_flush=false;fail_flush=0;
    same(DATA "/saves/slot-5/device/state","shared");
    for (unsigned n=6;n<=9;n++) {
        char path[512];assert(iz_game_slot_path(DATA,n,path,sizeof path) && !mkdir(path,0700));
    }
    assert(run()==IZ_SAVE_BACKUP_ERROR && !job.slot);
    check_sources();
    game=(IzSaveHistoryGame){.switch1=true,.title=donor};
    const char *root=KAI "/contents/0100001234567000";
    IzLayeredSettings cfg={.slot=2,.slot_selected=true};
    assert(iz_game_layout_prepare(root) && iz_layered_settings_write(root,&cfg));
    assert(iz_save_history_active_slot(APP,root,game)==2);
    source();
    roster[2].application_id=donor;
    roster[2].uid.uid[0]=19;
    assert(run()==IZ_SAVE_BACKUP_DONE && job.slot==3 && job.accounts==2 && !job.device);
    same(KAI "/contents/0100001234567000/saves/slot-3" UID "/nested/state","player");
    assert(access(KAI "/contents/0100001234567000/saves/slot-3/device",F_OK));
    check_sources();
    puts("PASS Switch 1 profiles, Switch 2 shared files, exact title, reserved slots, stale allocations, media errors, cancel and collisions");
}
