"""Exercise the actual slot picker, installation routes and D-pad actions on a synthetic card."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
src = (root / "src/browser.c").read_text()


def section(first, following, after=0):
    start = src.index(first, after)
    return src[start:src.index(following, start)]


host = r'''
#define _DEFAULT_SOURCE
#define _XOPEN_SOURCE 700
#include <ftw.h>
#include <dirent.h>
#include <errno.h>
#include "library_cache.h"
#include "layered/save_slot.h"
#include "settings.h"
#include "save_backup.h"
#include "install_layout.h"
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
typedef unsigned Result;
typedef struct {pthread_t id;void (*fn)(void*);void *arg;} Thread;
typedef IzLibraryEntry Entry;
enum {SWITCH_SAVE_FOLDERS=28, VIEW_LIBRARY, VIEW_FILES, VIEW_SAVES};
enum {DIALOG_NONE,DIALOG_OPTIONS,DIALOG_SWITCH_SAVES,DIALOG_SAVE_HISTORY,DIALOG_DIRECT_SLOT,DIALOG_LAYERED,DIALOG_LAYERED_WAIT,DIALOG_SAVE_BACKUP};
enum {HidNpadButton_A=1,HidNpadButton_B=2,HidNpadButton_X=4,grid_up=8,grid_down=16,HidNpadButton_Y=32,HidNpadButton_R=64,HidNpadButton_Minus=128};
enum {HOLD=1,DELAY=2};
#define R_SUCCEEDED(rc) (!(rc))
#define R_FAILED(rc) (!!(rc))
#define OLD "0100101000001000"
#define NEW "0100101000002000"
#define OLD_ID UINT64_C(0x0100101000001000)
#define NEW_ID UINT64_C(0x0100101000002000)
static pthread_t controller;
static atomic_int delay_next;
static atomic_bool in_read,release_read;
static bool deny_start,recovering,fail_rename,fail_cleanup,receipt_io;
typedef uint64_t u64;
typedef int FsFileSystem;
static bool lfs_in_place(void){return recovering;}
static bool iz_return_pending(void){return false;}
static bool lfs_language_pending(void){return false;}
static FsFileSystem *fsdevGetDeviceFileSystem(const char *name){
    static int sd;
    assert(!pthread_equal(pthread_self(),controller) && !strcmp(name,"sdmc"));return &sd;
}
static bool fail_commit;
static Result fsFsCommit(FsFileSystem *sd){assert(sd);if(fail_commit){fail_commit=false;return 1;}return 0;}
static Result fsFsRenameDirectory(FsFileSystem *sd,const char *src,const char *dst){
    char old[600],newpath[600];assert(sd);
    snprintf(old,sizeof old,"sdmc:%s",src);snprintf(newpath,sizeof newpath,"sdmc:%s",dst);
    return fail_rename || rename(old,newpath);
}
static int unlink_fixture(const char *p,const struct stat *st,int kind,struct FTW *f){
    (void)st;(void)kind;(void)f;return remove(p);
}
static Result fsFsDeleteDirectoryRecursively(FsFileSystem *sd,const char *path){
    char tmp[600];assert(sd && strstr(path,"/.deleting-"));
    snprintf(tmp,sizeof tmp,"sdmc:%s",path);
    return fail_cleanup || nftw(tmp,unlink_fixture,12,FTW_DEPTH|FTW_PHYS);
}
enum {IZ_LFS_SAVED_DATA=1,IZ_LAYERED_SLOT_ROW,IZ_LAYERED_SELF_SLOT_ROW};
typedef struct {
    int screen,cursor;uint64_t id;
    char data[256];
    struct {bool pending;} edits;
    struct {unsigned self_slot,slot;} settings;
} IzLayeredSession;
static unsigned iz_layered_effective_slot(const IzLayeredSession *l){return l->settings.slot;}
static uint64_t nanos(void){
    struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000000000+t.tv_nsec;
}
int __real_lstat(const char *p,struct stat *st);
int __wrap_lstat(const char *p,struct stat *st){
    assert(!pthread_equal(pthread_self(),controller));
    if (receipt_io && strstr(p,"/BreRun-restore.txt")) { errno=EIO;return -1; }
    if(strstr(p,OLD)){
        const int mode=atomic_exchange(&delay_next,0);
        if(mode==HOLD){
            atomic_store(&in_read,true);while(!atomic_load(&release_read))usleep(1000);
        } else if(mode==DELAY)usleep(120000);
    }
    return __real_lstat(p,st);
}
static void *launch(void *arg){Thread *t=arg;t->fn(t->arg);return NULL;}
static Result threadCreate(Thread *t,void (*fn)(void*),void *arg,void *s,unsigned size,int p,int c){
    (void)s;(void)size;(void)p;(void)c;t->fn=fn;t->arg=arg;return deny_start;
}
static Result threadStart(Thread *t){return pthread_create(&t->id,NULL,launch,t);}
static void threadWaitForExit(Thread *t){assert(!pthread_join(t->id,NULL));}
static void threadClose(Thread *t){(void)t;}
'''
folder_type = section("typedef struct { char path[512], label[64]; } SwitchSaveFolder;", "#ifndef IZ_PREVIEW")
worker_type = section("// Only the reader writes the discovered folders", "typedef enum { LAYERED_RESTORE")
browser = r'''
typedef struct {
    SaveSlotReader *slot_reader;
    SaveSlotRemoval slot_removal;
    IzLayeredSession layered;
    const char *self;
    Entry options_game;
    int view,save_return_view,dialog;
    bool switch_saves_active,switch_saves_loading;
    unsigned direct_slot,direct_present,direct_reserved,direct_cursor,direct_select;
    IzDirectBackups direct_backups; bool backup_queued,recovery_retry;
    size_t switch_save_count,switch_save_cursor;
    SwitchSaveFolder switch_saves[SWITCH_SAVE_FOLDERS];
    uint64_t return_member;
    char save_title[128],return_game[512],save_root[512],save_path[512],switch_save_focus[512],notice[256];
} Browser;
static bool join_path(char dst[512],const char *base,const char *leaf){
    return snprintf(dst,512,"%s/%s",base,leaf)<512;
}
static const char *display_name(const Entry *e){return e->name;}
static void notice(Browser *b,const char *s){snprintf(b->notice,sizeof b->notice,"%s",s ? s : "");}
static const char *ui_label(const char *s){return s;}
static void open_save_history(Browser *b,const char *self){assert(self==b->self);b->dialog=DIALOG_SAVE_HISTORY;}
static void switch_view(Browser *b,void *s,int v){(void)s;b->view=v;}
'''
selector = section("static bool add_switch_save_folder(", '#include "save_history_switch.inc"')
browser += r'''
#include "save_slot_actions.inc"
static bool has_save_shortcut(const Browser *b) { return b->options_game.switch1; }
static void open_layered_section(Browser *b, const char *self) {
    assert(self==b->self && b->options_game.switch1 && !b->options_game.nup);
    assert(b->dialog==DIALOG_OPTIONS && !b->switch_saves_loading && !b->switch_saves_active);
    b->dialog = DIALOG_LAYERED_WAIT;
}
static void open_nup_layered_saves(Browser *b, const char *self) {
    assert(self && b->options_game.nup && b->dialog==DIALOG_OPTIONS);
    b->dialog = DIALOG_LAYERED_WAIT;
}
'''
keys = section('    if (b->dialog == DIALOG_DIRECT_SLOT) {', '    if (b->dialog == DIALOG_SWITCH_CONTENT)',
               src.index('static bool update_dialog('))
keys = section('    if (b->slot_removal.phase == SLOT_REMOVED && keys)', '#ifdef IZ_DIRECT_ENGINE') + keys
controls = 'static bool key(Browser *b,unsigned keys){const char *self=b->self;void *scan=NULL;\n'+keys+'return false;}\n'
cases = r'''
static void game(Browser *b,uint64_t id,bool switch1,const char *name){
    b->options_game=(Entry){.title_id=id,.switch1=switch1};
    strcpy(b->options_game.name,name);open_saves(b);
    assert(b->dialog==DIALOG_SWITCH_SAVES && b->switch_saves_loading && b->switch_saves_active &&
        !b->switch_save_count && !b->switch_save_cursor && !strcmp(b->save_title,name));
}
static double wait_list(Browser *b){
    uint64_t worst=0;
    for(unsigned i=0;i<5000 && b->switch_saves_loading;++i){
        uint64_t t=nanos();poll_save_slots(b);uint64_t elapsed=nanos()-t;if(elapsed>worst)worst=elapsed;
        usleep(1000);
    }
    assert(!b->switch_saves_loading);return worst/1e6;
}
static void held_game(Browser *b){
    atomic_store(&delay_next,HOLD);atomic_store(&in_read,false);atomic_store(&release_read,false);
    game(b,OLD_ID,false,"Previous");
    for(unsigned i=0;i<5000 && !atomic_load(&in_read);++i){poll_save_slots(b);usleep(1000);}
    assert(atomic_load(&in_read) && !b->switch_save_count);
}
static void expect(Browser *b,size_t i,const char *path,const char *label){
    assert(i<b->switch_save_count && !strcmp(b->switch_saves[i].path,path) && !strcmp(b->switch_saves[i].label,label));
}
static void *restore_second_slot(void *ignored){
    (void)ignored;
    const char *root=KAIHEN_APP_ROOT "/contents/" NEW "";
    const char *slot=KAIHEN_APP_ROOT "/contents/" NEW "/saves/slot-1";
    char snapshot[512];assert(iz_game_layout_prepare(root));assert(iz_snapshot_layered_saves(slot,"manual-selector",snapshot,sizeof snapshot)==IZ_SAVE_BACKUP_DONE);
    assert(iz_copy_save_accounts_new(snapshot,root,"slot-2",true,NULL)==IZ_SAVE_BACKUP_DONE);
    return NULL;
}
static void return_after_restore(Browser *b){
    // The sorted slot-9 row moves when slot 2 is restored. Preserve its exact folder.
    const size_t old_count=b->switch_save_count;
    b->switch_save_cursor=2;
    assert(key(b,HidNpadButton_X) && b->dialog==DIALOG_SAVE_HISTORY && !b->switch_save_count);
    pthread_t history;assert(!pthread_create(&history,NULL,restore_second_slot,NULL));assert(!pthread_join(history,NULL));
    // Both exits of the history handler deliver DIALOG_SWITCH_SAVES.
    b->dialog=DIALOG_SWITCH_SAVES;
    assert(!b->switch_save_count && key(b,HidNpadButton_A) && b->dialog==DIALOG_SWITCH_SAVES);
    wait_list(b);assert(b->switch_save_count==old_count+1 && b->switch_save_cursor==3);
    expect(b,2,KAIHEN_APP_ROOT "/contents/" NEW "/saves/slot-2","LayeredFS slot 2");
    expect(b,3,KAIHEN_APP_ROOT "/contents/" NEW "/saves/slot-9","LayeredFS slot 9");
    assert(key(b,HidNpadButton_X) && b->dialog==DIALOG_SAVE_HISTORY);
    assert(!rmdir(KAIHEN_APP_ROOT "/contents/" NEW "/saves/slot-9"));
    b->dialog=DIALOG_SWITCH_SAVES;
    wait_list(b);assert(b->switch_save_count==old_count && !b->switch_save_cursor);
}

#define SAVES KAIHEN_APP_ROOT "/contents/" NEW "/saves/"
#define DIRECT SAVES "direct/slot-1"
#define LAYER SAVES "slot-1"
#define PROGRESS "/0123456789abcdef0123456789abcdef/progress.bin"
static void finish_job(Browser *b,SaveSlotPhase expected){
    for(int i=0;i<5000 && (b->slot_reader || slot_job_pending(&b->slot_removal) || b->switch_saves_loading);i++){
        poll_save_slots(b);usleep(1000);
    }
    assert(!b->slot_reader && b->slot_removal.phase==expected && !b->switch_saves_loading);
}
static void review(Browser *b){
    assert(key(b,HidNpadButton_Minus) && b->slot_removal.phase==SLOT_CHECK);
    assert(!key(b,HidNpadButton_A));finish_job(b,SLOT_CONFIRM);
    assert(!key(b,HidNpadButton_A|HidNpadButton_Minus));
}
#define GAME_ROOT KAIHEN_APP_ROOT "/contents/" NEW
static enum { SCAN_OK, BAD_OPEN, BAD_READ, SHORT_READ, BAD_CLOSE } scan_fault;
static DIR *test_root;
DIR *__real_opendir(const char *);
DIR *__wrap_opendir(const char *path) {
    if (!scan_fault || strcmp(path,GAME_ROOT)) return __real_opendir(path);
    if (scan_fault==BAD_OPEN) {errno=EIO;return NULL;}
    test_root=__real_opendir(path);
    return test_root;
}
struct dirent *__real_readdir(DIR *);
struct dirent *__wrap_readdir(DIR *dir) {
    if (dir==test_root && (scan_fault==BAD_READ || scan_fault==SHORT_READ)) {
        errno=scan_fault==BAD_READ ? EIO : 0;
        return NULL;
    }
    return __real_readdir(dir);
}
int __real_closedir(DIR *);
int __wrap_closedir(DIR *dir) {
    const bool fail=dir==test_root && scan_fault==BAD_CLOSE;
    if (dir==test_root) test_root=NULL;
    int rc=__real_closedir(dir);
    if (fail) {errno=EIO;return -1;}
    return rc;
}
static void uncommitted(Browser *b,const char *path) {
    FILE *marker=fopen(path,"wx");
    assert(marker && !fclose(marker));
    assert(key(b,HidNpadButton_Minus));
    finish_job(b,SLOT_FAILED);
    assert(key(b,HidNpadButton_B));
    assert(!access(LAYER PROGRESS,F_OK) && !unlink(path));
}
static void deletion(Browser *b){
    game(b,NEW_ID,true,"New");wait_list(b);
    assert(!access(DIRECT PROGRESS,F_OK) && !access(LAYER PROGRESS,F_OK));
    assert(key(b,HidNpadButton_Y) && b->dialog==DIALOG_DIRECT_SLOT);
    b->recovery_retry=true;
    key(b,HidNpadButton_X);assert(!b->backup_queued);
    b->recovery_retry=false;
    assert(key(b,HidNpadButton_X) && b->backup_queued && b->dialog==DIALOG_SAVE_BACKUP);
    assert(b->direct_backups.mode==IZ_DIRECT_DUPLICATE);
    b->dialog=DIALOG_DIRECT_SLOT;b->backup_queued=false;
    review(b);assert(b->slot_removal.direct && key(b,HidNpadButton_B));
    assert(!access(DIRECT PROGRESS,F_OK));
    review(b);recovering=true;assert(key(b,HidNpadButton_A));finish_job(b,SLOT_FAILED);recovering=false;
    assert(!access(DIRECT PROGRESS,F_OK) && key(b,HidNpadButton_B));
    review(b);
    FILE *marker=fopen(DIRECT "/.brerun-snapshot-pending","wb");assert(marker && !fclose(marker));
    assert(key(b,HidNpadButton_A));finish_job(b,SLOT_FAILED);assert(key(b,HidNpadButton_B));
    assert(!access(DIRECT PROGRESS,F_OK) && !unlink(DIRECT "/.brerun-snapshot-pending"));
    // Same path, same file size and unchanged slot directory timestamps.
    review(b);
    FILE *changed=fopen(DIRECT PROGRESS,"r+b");
    assert(changed && fputs("newest",changed)>0 && !fclose(changed));
    assert(key(b,HidNpadButton_A));finish_job(b,SLOT_FAILED);
    assert(!access(DIRECT PROGRESS,F_OK) && key(b,HidNpadButton_B));
    review(b);fail_commit=true;assert(key(b,HidNpadButton_A));finish_job(b,SLOT_FAILED);
    assert(!access(DIRECT PROGRESS,F_OK) && key(b,HidNpadButton_B));
    review(b);fail_rename=true;assert(key(b,HidNpadButton_A));finish_job(b,SLOT_FAILED);fail_rename=false;
    assert(!access(DIRECT PROGRESS,F_OK) && key(b,HidNpadButton_B));
    review(b);strcpy(b->slot_removal.path,LAYER);
    assert(key(b,HidNpadButton_A));finish_job(b,SLOT_FAILED);assert(key(b,HidNpadButton_B));
    assert(!access(LAYER PROGRESS,F_OK));
    review(b);assert(key(b,HidNpadButton_A));finish_job(b,SLOT_REMOVED);
    assert(access(DIRECT,F_OK) && !access(LAYER PROGRESS,F_OK) && !b->direct_present);
    assert(!key(b,HidNpadButton_Minus));assert(key(b,HidNpadButton_B));
    assert(!strcmp(b->switch_saves[0].path,LAYER));
    review(b);assert(!b->slot_removal.direct && key(b,HidNpadButton_B));
    b->dialog=DIALOG_LAYERED;
    b->layered=(IzLayeredSession){.id=NEW_ID,.screen=IZ_LFS_SAVED_DATA,.cursor=IZ_LAYERED_SLOT_ROW,
        .data=KAIHEN_APP_ROOT "/contents/" NEW,.settings.slot=1};
    b->layered.edits.pending=true;assert(!key(b,HidNpadButton_Minus));b->layered.edits.pending=false;
    uncommitted(b,LAYER "/.brerun-import-publication");
    uncommitted(b,LAYER "/.brerun-restore-publication");
    for(int fault=BAD_OPEN;fault<=BAD_CLOSE;fault++){
        review(b);
        scan_fault=fault;
        assert(key(b,HidNpadButton_A));
        finish_job(b,SLOT_FAILED);
        scan_fault=SCAN_OK;
        assert(!test_root && !access(LAYER PROGRESS,F_OK) && key(b,HidNpadButton_B));
    }
    const char *attempt=GAME_ROOT "/.restore-0a0a0a";
    const char *receipt=GAME_ROOT "/.restore-0a0a0a/BreRun-restore.txt";
    assert(!mkdir(attempt,0700));
    FILE *record=fopen(receipt,"wx");
    assert(record && fputs("BreRun save restore staging v2\nTarget: slot-1\n",record)>0 && !fclose(record));
    assert(key(b,HidNpadButton_Minus));finish_job(b,SLOT_FAILED);assert(key(b,HidNpadButton_B));
    assert(!access(LAYER PROGRESS,F_OK));
    record=fopen(receipt,"w");
    assert(record && fputs("BreRun save restore staging v2\nTarget: slot-2\n",record)>0 && !fclose(record));
    review(b);receipt_io=true;assert(key(b,HidNpadButton_A));finish_job(b,SLOT_FAILED);receipt_io=false;
    assert(key(b,HidNpadButton_B));
    assert(!access(LAYER PROGRESS,F_OK) && !unlink(receipt) && !rmdir(attempt));
    review(b);assert(key(b,HidNpadButton_A));finish_job(b,SLOT_REMOVED);
    assert(access(LAYER,F_OK) && !access(SAVES "slot-2",F_OK));
    assert(!access(KAIHEN_APP_ROOT "/contents/" NEW "/backups/slot-1",F_OK));
    b->layered.cursor=IZ_LAYERED_SELF_SLOT_ROW;
    assert(!key(b,HidNpadButton_Minus)); // Installed game's system save.
    b->layered.settings.self_slot=2;
    review(b);fail_cleanup=true;assert(key(b,HidNpadButton_A));finish_job(b,SLOT_FAILED);fail_cleanup=false;
    assert(access(SAVES "slot-2",F_OK) && !access(KAIHEN_APP_ROOT "/contents/" NEW "/.deleting-layered-slot-2",F_OK));
    assert(key(b,HidNpadButton_B));
}
int main(void){
    controller=pthread_self();Browser b={.self=KAIHEN_APP_ROOT "/launcher.nro",.view=VIEW_LIBRARY};
    atomic_store(&delay_next,DELAY);uint64_t t=nanos();game(&b,OLD_ID,false,"Old");double enter=(nanos()-t)/1e6;
    double worst=wait_list(&b);double elapsed=(nanos()-t)/1e6;
    assert(enter<55 && worst<55 && elapsed>=100);
    assert(b.switch_save_count==3);
    expect(&b,0,KAIHEN_APP_ROOT "/contents/" OLD "/saves/direct/slot-1","Direct slot 1  /  Active");
    expect(&b,1,KAIHEN_APP_ROOT "/contents/" OLD "/saves/slot-1","LayeredFS slot 1");
    expect(&b,2,KAIHEN_APP_ROOT "/contents/" OLD "/saves/slot-5","LayeredFS slot 5");
    assert(key(&b,grid_down) && b.switch_save_cursor==1);
    assert(key(&b,HidNpadButton_A) && b.view==VIEW_SAVES && b.dialog==DIALOG_NONE &&
        !strcmp(b.save_path,KAIHEN_APP_ROOT "/contents/" OLD "/saves/slot-1") && !strcmp(b.save_root,b.save_path));
    b.view=VIEW_FILES;
    held_game(&b);t=nanos();assert(key(&b,HidNpadButton_B) && b.dialog==DIALOG_OPTIONS && !b.switch_saves_active);
    game(&b,NEW_ID,true,"New");assert(b.save_return_view==VIEW_FILES);
    for(unsigned i=0;i<10000;++i){poll_save_slots(&b);assert(!b.switch_save_count);}
    double back=(nanos()-t)/1e6;assert(back<55);
    atomic_store(&release_read,true);wait_list(&b);
    expect(&b,0,KAIHEN_APP_ROOT "/contents/" NEW "/saves/direct/slot-1","Direct slot 1  /  Active");
    expect(&b,1,KAIHEN_APP_ROOT "/contents/" NEW "/saves/slot-1","LayeredFS slot 1");
    expect(&b,2,KAIHEN_APP_ROOT "/contents/" NEW "/saves/slot-9","LayeredFS slot 9");
    assert(b.switch_save_count==3);
    return_after_restore(&b);
    assert(b.direct_slot==1 && key(&b,HidNpadButton_Y) && b.dialog==DIALOG_DIRECT_SLOT);
    assert(key(&b,grid_down) && b.direct_cursor==2);
    assert(key(&b,HidNpadButton_A) && !b.switch_saves_loading && strstr(b.notice,"Reserved"));
    assert(b.direct_slot==1 && key(&b,grid_down) && b.direct_cursor==3);
    assert(key(&b,HidNpadButton_A) && b.switch_saves_loading);
    wait_list(&b);assert(b.direct_slot==3 && b.dialog==DIALOG_SWITCH_SAVES);
    assert(key(&b,HidNpadButton_Y) && b.direct_cursor==3);
    assert(key(&b,grid_up) && b.direct_cursor==2);
    assert(key(&b,grid_up) && b.direct_cursor==1);
    assert(!mkdir(KAIHEN_APP_ROOT "/contents/" NEW "/loader.cfg.tmp",0777));
    assert(key(&b,HidNpadButton_A));wait_list(&b);
    assert(b.dialog==DIALOG_DIRECT_SLOT && b.direct_slot==3 && strstr(b.notice,"Previous slot kept"));
    assert(!rmdir(KAIHEN_APP_ROOT "/contents/" NEW "/loader.cfg.tmp"));
    assert(key(&b,HidNpadButton_A));wait_list(&b);assert(b.direct_slot==1);

    // History stays accessible while looking for slots; returning starts a fresh search.
    held_game(&b);assert(key(&b,HidNpadButton_X) && b.dialog==DIALOG_SAVE_HISTORY);
    atomic_store(&release_read,true);
    for(unsigned i=0;b.slot_reader && i<5000;++i){poll_save_slots(&b);usleep(1000);}
    assert(!b.slot_reader && !b.switch_save_count);
    b.dialog=DIALOG_SWITCH_SAVES;wait_list(&b);assert(b.switch_save_count==3);
    assert(key(&b,HidNpadButton_B));game(&b,0,false,"Missing");wait_list(&b);
    assert(b.dialog==DIALOG_OPTIONS && !b.switch_save_count && strstr(b.notice,"locate"));
    deny_start=true;game(&b,NEW_ID,true,"OOM");wait_list(&b);
    assert(!b.slot_reader && b.dialog==DIALOG_OPTIONS && strstr(b.notice,"start"));
    deny_start=false;game(&b,UINT64_C(0x0100101000003000),false,"Empty");wait_list(&b);
    assert(b.dialog==DIALOG_SWITCH_SAVES && !b.switch_save_count && !b.slot_reader);
    assert(key(&b,HidNpadButton_R) && b.dialog==DIALOG_SWITCH_SAVES && b.switch_saves_active);
    game(&b,NEW_ID,true,"Switch 1 Direct");wait_list(&b);
    assert(key(&b,HidNpadButton_R) && b.dialog==DIALOG_LAYERED_WAIT && !b.switch_saves_active);
    game(&b,NEW_ID,false,"Switch 2 Direct");wait_list(&b);
    b.options_game.nup=true;
    assert(key(&b,HidNpadButton_R) && b.dialog==DIALOG_LAYERED_WAIT && !b.switch_saves_active);
    deletion(&b);
    printf("120 ms lookup: picker entry %.3f ms, worst UI poll %.3f ms, discovery %.1f ms; back/new game/10k polls %.3f ms.\n",
           enter,worst,elapsed,back);
}
'''
source = host + folder_type + worker_type + browser + selector + controls + cases
with tempfile.TemporaryDirectory() as temp:
    tmp = Path(temp)
    (tmp / "selector.c").write_text(source)
    for install in ("nx2-brerun", "nx2-brerun-test"):
        card = tmp / install
        for layout in ("nx2-brerun", "nx2-brerun-test"):
            base = card / "sdmc:/switch" / layout
            for slot in ("direct/slot-1", "slot-1", "slot-5", "slot-10"):
                (base / "contents/0100101000001000/saves" / slot).mkdir(parents=True)
            for slot in ("direct/slot-1", "slot-1", "slot-9"):
                (base / "contents/0100101000002000/saves" / slot).mkdir(parents=True)
        profile=(card / "sdmc:/switch" / install / "contents/0100101000002000/saves" /
                 "slot-1/0123456789abcdef0123456789abcdef")
        profile.mkdir()
        (profile/"progress.bin").write_bytes(b"fixture")
        direct=profile.parents[1]/"direct/slot-1"/profile.name
        direct.mkdir()
        (direct/"progress.bin").write_bytes(b"direct")
        (card / "sdmc:/iz2s/modules/nx-brerun/nsz-0100101000002000/save-lfs-4").mkdir(parents=True)
        flags = ["-DIZ_BRERUN_TEST_INSTALL"] if install.endswith("-test") else []
        subprocess.run([os.environ.get("CC", "cc"), "-std=gnu17", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-ffunction-sections", "-fdata-sections", "-DIZ_HAS_SWITCH1", *flags,
                        *shlex.split(os.environ.get("CFLAGS", "")), "-pthread", "-Isrc", tmp / "selector.c",
                        "src/settings.c", "src/save_backup.c", "src/layered/save_slot.c",
                        "-Wl,--gc-sections,--wrap=lstat,--wrap=opendir,--wrap=readdir,--wrap=closedir", "-lcrypto", "-o", tmp / "picker"],
                       cwd=root, check=True)
        subprocess.run([tmp / "picker"], cwd=card, check=True, timeout=20)
        other="nx2-brerun-test" if install=="nx2-brerun" else "nx2-brerun"
        assert (card/"sdmc:/switch"/other/"contents/0100101000002000/saves/direct/slot-1").is_dir()
print("Slot picker passed both roots, pending import/restore, read/close failure, short scan, cancellation, deletion and recovery.")
