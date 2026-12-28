"""Drive the Direct picker and verify that normal archive selection stays independent."""
from pathlib import Path
import tempfile
import subprocess
repo = Path(__file__).resolve().parents[1]
src = (repo / 'src/switch1/direct_launch.inc').read_text()
handler = src[src.index('static bool br_direct_choice'):src.rindex('#endif')]
code = r'''
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <assert.h>
typedef uint64_t u64;
enum {IZ_LFS_SETTINGS, IZ_LFS_CHOOSE_DIRECT, IZ_LFS_CHOOSE_ARCHIVE, IZ_LAYERED_ARCHIVE_TITLES=4,
      DIALOG_LAYERED, DIALOG_EXTERNAL_GAMES, GAME_OPTIONS};
enum {grid_up=1, grid_down=2, HidNpadButton_A=4, HidNpadButton_B=8};
typedef struct { int screen, history_count, cursor, archive_count; char name[128]; struct { u64 title; } choices[4]; } IzLayeredSession;
typedef struct { u64 title_id; } Entry;
typedef struct { int previous; const char *engine_error; Entry entry; bool direct_import_requested; } LayeredWork;
typedef struct { IzLayeredSession layered; LayeredWork layered_work; int dialog; } Browser;
static u64 launched;
static int errors;
static int imports;
static void br_direct_begin_import(Browser *b) { assert(b->layered_work.direct_import_requested); ++imports; }
static void direct_note(Browser *b,const char *s) {(void)b; assert(s); ++errors;}
static const char *display_name(Entry *entry) {(void)entry;return "Collection";}
static void br_launch_engine(Browser *b,u64 id) {launched=id; b->dialog=b->layered_work.previous;}
''' + handler + r'''
int main(void) {
    for(int parent=DIALOG_EXTERNAL_GAMES;parent<=GAME_OPTIONS;++parent) {
        Browser b={0}; b.layered_work.previous=parent;
        IzLayeredSession *l=&b.layered;
        l->choices[0].title=11; l->choices[1].title=22;
        launched=0;
        l->archive_count=2; br_direct_finish(&b);
        assert(b.dialog==DIALOG_LAYERED && l->screen==IZ_LFS_CHOOSE_DIRECT);
        assert(!br_direct_choice(&b,0));
        assert(br_direct_choice(&b,grid_down) && l->cursor==1);
        assert(br_direct_choice(&b,HidNpadButton_A|HidNpadButton_B));
        assert(b.dialog==parent && !launched && !l->archive_count);
        l->screen=IZ_LFS_CHOOSE_ARCHIVE; l->archive_count=2;
        assert(!br_direct_choice(&b,HidNpadButton_A) && !launched);
        br_direct_finish(&b); br_direct_choice(&b,grid_down);
        br_direct_choice(&b,grid_down); br_direct_choice(&b,HidNpadButton_A);
        assert(launched==22 && b.dialog==parent && !l->archive_count);
        launched=0; l->archive_count=2; br_direct_finish(&b); l->cursor=2;
        assert(br_direct_choice(&b,HidNpadButton_A) && !launched && b.dialog==parent);
        b.layered_work.direct_import_requested=true;
        br_direct_finish(&b);
        assert(imports==parent-DIALOG_EXTERNAL_GAMES+1 && !launched);
        b.layered_work.engine_error="Cannot read game"; br_direct_finish(&b);
        assert(!launched && b.dialog==parent);
        assert(imports==parent-DIALOG_EXTERNAL_GAMES+1);
        b.layered_work.direct_import_requested=false;
        b.layered_work.engine_error=NULL; b.layered_work.entry.title_id=33;
        l->archive_count=1; br_direct_finish(&b); assert(launched==33);
    }
    assert(errors==2);
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp)/'direct'
    subprocess.run(['cc','-x','c','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-', '-o',exe],input=code,text=True,check=True)
    subprocess.run([exe],check=True)
print('Multi-game selection, cancellation, out-of-bounds, SD and external returns passed.')

# Direct resumes only after confirmation, and deletion is never the default.
resume = src[src.index('static void br_direct_begin_import'):src.index('// This picker belongs')]
code = r'''
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
typedef uint64_t u64;
enum { HidNpadButton_A=1, HidNpadButton_B=2, HidNpadButton_X=4,
       DIALOG_NONE=0, DIALOG_NSP=5, LAYERED_DIRECT_INSPECT=6, DIALOG_ARCHIVES=7 };
typedef struct { bool writing, finished, space_known, manage; u64 available,required; } BrNspPlan;
typedef struct { int previous; bool direct_import_requested; struct {u64 title_id;} entry; BrNspPlan nsp; } LayeredWork;
typedef struct { LayeredWork layered_work; int dialog; } Browser;
static int launches, deletes, notes, writes;
static bool blocked, removed;
static bool br_direct_blocked(void){return blocked;}
static bool br_nsp_remove_source(BrNspPlan *p){assert(p->finished); ++deletes; return removed;}
static void br_launch_engine(Browser *b,u64 id){assert(b->dialog==DIALOG_NONE && id==77); ++launches;}
static void direct_note(Browser *b,const char *s){assert(b && *s); ++notes;}
static void start_layered_work(Browser *b,const char *self,int action) {
    assert(b->layered_work.nsp.writing && self && action==LAYERED_DIRECT_INSPECT); ++writes;
}
''' + resume + r'''
int main(void) {
    Browser b={0};
    b.layered_work.entry.title_id=77;
    BrNspPlan *p=&b.layered_work.nsp;
    br_direct_begin_import(&b);
    assert(b.dialog==DIALOG_NSP && !br_nsp_input(&b,"app",1));
    p->space_known=true; p->required=12; p->available=11;
    assert(!br_nsp_input(&b,"app",1) && !writes);
    p->available=12;
    assert(br_nsp_input(&b,"app",1) && writes==1 && !launches && !deletes);
    p->finished=true;
    assert(br_nsp_input(&b,"app",6) && !launches && !deletes);
    assert(br_nsp_input(&b,"app",1) && launches==1 && !deletes);
    assert(br_nsp_input(&b,"app",5) && launches==2 && !deletes);
    blocked=true;
    assert(br_nsp_input(&b,"app",4) && launches==2 && !deletes && notes==1);
    blocked=false;
    assert(br_nsp_input(&b,"app",4) && launches==2 && deletes==1 && notes==2);
    removed=true;
    assert(br_nsp_input(&b,"app",4) && launches==3 && deletes==2);
    b.layered_work.nsp.manage=true;
    b.layered_work.previous=DIALOG_ARCHIVES;
    assert(br_nsp_input(&b,"app",1) && launches==3 && deletes==2 && b.dialog==DIALOG_ARCHIVES);
    assert(br_nsp_input(&b,"app",4) && launches==3 && deletes==3 && b.dialog==DIALOG_ARCHIVES);
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp)/'direct'
    subprocess.run(['cc','-x','c','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-', '-o',exe],input=code,text=True,check=True)
    subprocess.run([exe],check=True)
print('Direct preparation, capacity checks, keep, cancel, explicit deletion and recovery guard passed.')

# Prepared archives are accepted only after the importer matched the selected
# base/update. The original source path remains the library return target.
prepared = src[src.index('static const char *br_direct_prepared'):src.index('static bool br_nsp_progress')]
code = r'''
#include "switch1/direct_romfs.h"
#include <sys/stat.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>
#include <assert.h>
#include <string.h>
#include <unistd.h>
typedef struct {
    char path[512],direct_folder[512],selected_update[512];
    bool use_update, direct_import_requested;
    struct { uint64_t title_id; bool loose,collection,arm32; } entry;
} LayeredWork;
static uint64_t game=0x0100000000300000ULL;
static bool matched=true, split_valid=true;
static unsigned char arch=1;
static bool iz_switch1_import_member(const char *path,uint64_t member,char *folder,uint64_t *id,unsigned char *flags) {
    assert(!member || member==game);
    assert(!strcmp(path,"sdmc:/Base.nsz"));
    strcpy(folder,"prepared"); *id=game; *flags=arch; return matched;
}
static bool iz_layered_split_image(const char *path,uint64_t *bytes) {
    assert(!strcmp(path,"prepared/romfs.bin")); *bytes=2048; return split_valid;
}
static uint64_t iz_probe_exefs_title(const char *folder) { assert(!strcmp(folder,"prepared")); return game; }
static bool iz_probe_loose(const char *folder,uint64_t *bytes,uint64_t *id) {
    *id=iz_probe_exefs_title(folder); *bytes=128; return true;
}
''' + prepared + r'''
int main(void) {
    LayeredWork request={.path="sdmc:/Base.nsz",.selected_update="patch.nsp",.use_update=true};
    LayeredWork w=request;
    assert(br_direct_prepared(&w));
    assert(!mkdir("prepared",0700));
    FILE *f=fopen("prepared/romfs.bin","wb");
    assert(f && !ftruncate(fileno(f),128) && !fclose(f));
    matched=false;
    assert(!br_direct_prepared(&w) && w.direct_import_requested && !w.entry.loose);
    assert(!*w.direct_folder); // A proposed cache folder must never override a standalone NSP.
    assert(!strcmp(w.selected_update,"patch.nsp"));
    assert(br_direct_prepared(&w)); // A second miss after import must stop.
    matched=true;
    assert(!br_direct_prepared(&w) && !w.direct_import_requested && w.entry.loose);
    w=request;
    arch=0; assert(strstr(br_direct_prepared(&w),"32-bit") && w.entry.arm32); arch=1;
    w.entry.title_id=game+0x2000; assert(br_direct_prepared(&w));
    w=request; assert(!br_direct_prepared(&w));
    assert(w.entry.loose && w.entry.title_id==game && !w.use_update && !*w.selected_update);
    assert(!strcmp(w.direct_folder,"prepared") && !strcmp(w.path,request.path));
    assert(!unlink("prepared/romfs.bin") && !mkdir("prepared/romfs.bin",0700));
    w=request; assert(br_direct_prepared(&w)); // Empty part directory.
    f=fopen("prepared/romfs.bin/00","wb");
    assert(f && !ftruncate(fileno(f),1024) && !fclose(f));
    assert(br_direct_prepared(&w)); // A missing second part cannot match the expected total.
    f=fopen("prepared/romfs.bin/02","wb");
    assert(f && !ftruncate(fileno(f),1024) && !fclose(f));
    assert(br_direct_prepared(&w)); // Gap.
    assert(!rename("prepared/romfs.bin/02","prepared/romfs.bin/01"));
    split_valid=false; assert(br_direct_prepared(&w)); split_valid=true;
    assert(!br_direct_prepared(&w));
    assert(!unlink("prepared/romfs.bin/00") && !unlink("prepared/romfs.bin/01"));
    assert(!rmdir("prepared/romfs.bin"));
    char image[544];
    bool dir;
    uint64_t expected;
    const char *files[]={"prepared/romfs.bin.00","prepared/romfs.bin.02","prepared/romfs.bin.01"};
    for (int i=0;i<3;++i) {
        f=fopen(files[i],"wb");
        assert(f && !ftruncate(fileno(f),i==1?16:56) && !fclose(f));
        w=request;
        if (i<2) assert(br_direct_prepared(&w));
    }
    assert(br_direct_romfs("prepared",image,sizeof image,&expected,&dir));
    assert(!dir && expected==128 && !strcmp(image,files[0]));
    assert(!br_direct_prepared(&w) && w.entry.loose && !w.use_update);
    assert(!br_direct_romfs("prepared",image,12,&expected,&dir));
    assert(!mkdir("prepared/romfs.bin",0700));
    w=request; assert(br_direct_prepared(&w));
    assert(!rmdir("prepared/romfs.bin"));
    assert(!truncate(files[1],15));
    w=request; assert(br_direct_prepared(&w)); // probe and part inventory disagree
    assert(!truncate(files[2],54));
    assert(!br_direct_romfs("prepared",image,sizeof image,&expected,&dir));
    assert(!unlink(files[0]));
    assert(!br_direct_romfs("prepared",image,sizeof image,&expected,&dir));
    f=fopen("prepared/romfs.bin","wb");
    assert(f && !ftruncate(fileno(f),128) && !fclose(f));
    // Stale 01 and 02 must not be hidden just because 00 is missing.
    assert(!br_direct_romfs("prepared",image,sizeof image,&expected,&dir));
    assert(!unlink(files[1]) && !unlink(files[2]));
    assert(br_direct_romfs("prepared",image,sizeof image,&expected,&dir) && !dir && expected==128);
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp)/'nsz'
    subprocess.run(['cc','-I',repo/'src','-x','c','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-', '-o',exe],input=code,text=True,check=True)
    subprocess.run([exe],cwd=tmp,check=True)
print('Prepared NSZ: whole and split images, missing cache, mismatched update/title and architecture passed.')

# Use the actual menu picker, argument encoding and embedded runtime receiver
# with fake console accounts. A failed choice must never select the first user.
picker = src[src.index('static bool br_pick_profile'):src.index('static void br_launch_engine')]
code = r'''
#include <assert.h>
#include "switch1/direct_profile.h"
enum { IZ_LAYERED_ARCHIVE_TITLES=3, PselUiMode_UserSelector=1, AccountServiceType_Application=2 };
typedef int Result;
#define R_SUCCEEDED(r) ((r)==0)
#define R_FAILED(r) ((r)!=0)
typedef struct { uint64_t uid[2]; } AccountUid;
typedef struct { int dummy; } AccountProfile;
typedef struct { struct {bool is_skip_enabled, show_skip_button;} settings; } PselUiSettings;
typedef struct { int archive_count; struct { uint64_t title; bool selects_user; } choices[3]; } IzLayeredSession;
typedef struct { IzLayeredSession layered; struct {bool direct_own_user;} layered_work; bool profile_picker_returned; } Browser;
static int pick, errors, opened, closed, captured, removed, fail, nx2_game_startup_user_account=1;
static AccountUid chosen={{0xabcdef1234567890ULL,0x42}};
static void direct_note(Browser *b,const char *s){ (void)b; assert(s); ++errors; }
static Result pselUiCreate(PselUiSettings *p,int mode){assert(mode==1);p->settings.is_skip_enabled=true;return fail==1;}
static void pselUiSetSkipButtonEnabled(PselUiSettings *p,bool on){p->settings.show_skip_button=on;}
static Result pselUiShow(PselUiSettings *p,AccountUid *out){
    assert(!p->settings.is_skip_enabled && !p->settings.show_skip_button);
    ++pick; if (fail!=2) *out=chosen; return fail==3;
}
static bool accountUidIsValid(const AccountUid *a){ return a->uid[0] || a->uid[1]; }
static Result accountInitialize(int mode){assert(mode==2); ++opened; return 0;}
static void accountExit(void){++closed;}
static void accountGetPreselectedUser(AccountUid *a){ a->uid[0]=555; }
static Result accountGetProfile(AccountProfile *p,AccountUid a){
    assert(!memcmp(&a,&chosen,sizeof a)); p->dummy=1;return removed;
}
static void accountProfileClose(AccountProfile *p){assert(p->dummy==1);}
static void nx2_preselected_set(uint64_t a,uint64_t b){
    assert(a==chosen.uid[0] && b==chosen.uid[1]); ++captured;
}
static void nx2_log(const char *text){ assert(!strstr(text,"abcdef")); }
static uint64_t activity_uid[2];
void br_activity_select(uint64_t a,uint64_t b) { activity_uid[0]=a; activity_uid[1]=b; }
#include "switch1/direct_profile_runtime.inc"
''' + picker + r'''
int main(void) {
    Browser b={0}; b.layered.archive_count=2;
    b.layered.choices[0].title=11; b.layered.choices[0].selects_user=true;
    b.layered.choices[1].title=22;
    char args[128]="start";
    assert(br_pick_profile(&b,22,args,sizeof args));
    assert(b.profile_picker_returned && pick==1 && !errors);
    assert(!strcmp(args,"start --profile=abcdef12345678900000000000000042"));
    char *av[]={"loader","game",args+6,"--profile=game"};
    assert(br_capture_profile(3,av) && captured==1);
    assert(!memcmp(activity_uid,chosen.uid,sizeof activity_uid));
    removed=1; assert(!br_capture_profile(3,av)); removed=0;
    assert(!br_capture_profile(4,av) && !br_capture_profile(2,av));
    assert(!br_capture_profile(3,(char *[]){"l","g","--profile=00000000000000000000000000000000"}));
    assert(!br_capture_profile(3,(char *[]){"l","g","--profile=abcdef1234567890000000000000004z"}));
    assert(!br_capture_profile(3,(char *[]){"l","g","--profile=1234"}));
    nx2_game_startup_user_account=0;
    assert(br_capture_profile(3,av) && captured==1); // loaded metadata takes priority
    assert(!activity_uid[0] && !activity_uid[1]);
    strcpy(args,"start");
    assert(br_pick_profile(&b,11,args,sizeof args) && pick==1);
    assert(!strcmp(args,"start --profile=game") && br_capture_profile(3,av));
    nx2_game_startup_user_account=1; assert(!br_capture_profile(3,av));
    b.layered.archive_count=0; b.layered_work.direct_own_user=true;
    strcpy(args,"start"); assert(br_pick_profile(&b,33,args,sizeof args) && pick==1);
    b.layered_work.direct_own_user=false;
    for (fail=1;fail<=3;fail++) {
        strcpy(args,"start");
        assert(!br_pick_profile(&b,22,args,sizeof args) && !strcmp(args,"start"));
    }
    fail=0; assert(!br_pick_profile(&b,22,args,12));
    assert(captured==1 && opened==closed && errors>=2);
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp)/'profile'
    subprocess.run(['cc','-x','c','-Wall','-Wextra','-Werror','-Isrc','-fsanitize=address,undefined','-', '-o',exe],
                   cwd=repo,input=code,text=True,check=True)
    subprocess.run([exe],check=True)
print('Direct user picker, handoff, selected title, game-managed accounts, invalid selection, cancel and missing profile passed.')
