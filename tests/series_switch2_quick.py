"""Exercise the browser's real one-shot routes and current Switch 2 donor filters."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
browser = (repo / "src/browser.c").read_text()
flow = (repo / "src/layered/upstream/lfs_run.c").read_text()


def section(source, start, end):
    a = source.index(start)
    return source[a:source.index(end, a)]


code = r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "library_cache.h"
#include "launch_error.h"
#include "layered/upstream/lfs_run.h"
#include "layered/donor_fit.h"
typedef IzLibraryEntry Entry;
enum { VIEW_LIBRARY, DIALOG_NONE, NUP_INTENT_PLAY, GAME_OPTION_DIRECT_PROFILE };
typedef struct {
    bool quick_layered, recovery_retry, options_from_layered, direct_launch_retry, direct_error_log, direct_retry_has_profile;
    int dialog, profile_launch_return, view;
    IzLaunchError launch_error;
    IzLibraryFocus launch_focus;
    struct { bool active; } layered_options;
    Entry options_game;
} Browser;
#define GUEST UINT64_C(0x0400486024dec000)
#define HOST UINT64_C(0x040012f028bc2000)
#define PREVIOUS UINT64_C(0x0400ddb020648000)
static int nup, loose;
static uint64_t probed = GUEST;
static bool incomplete;
static bool game_option_available(const Entry *e,int opt) {
    assert(opt==GAME_OPTION_DIRECT_PROFILE);
    return (e->loose || e->nup) && !e->layered_only && !e->switch1 && !e->incomplete && !e->needs_exefs;
}
static void open_game_options(Browser *b,const Entry *e,bool layered) {assert(!layered);b->options_game=*e;}
static void open_nup_prepare(Browser *b,int intent) {
    assert(b->options_game.title_id==GUEST && b->options_game.nup && intent==NUP_INTENT_PLAY);
    assert(!b->direct_retry_has_profile && !b->direct_launch_retry);
    ++nup;
}
static void open_layered(Browser *b,const char *app,const char *path,const Entry *e,bool settings) {
    assert(!strcmp(path,"sdmc:/Games/folder") && app && e->title_id==GUEST);
    assert(e->layered_only && !b->options_game.layered_only && !settings);
    ++loose;
}
static const char *view_path(Browser *b) {(void)b;return "sdmc:/";}
static bool join_path(char *out,const char *base,const char *name) {return snprintf(out,512,"%s%s",base,name)<512;}
static void notice(Browser *b,const char *msg) {(void)b;(void)msg;assert(0);}
static bool iz_probe_loose(const char *p,uint64_t *size,uint64_t *title) {
    (void)p;*size=100;*title=probed;return true;
}
static bool iz_probe_nup_parts(const char *p,NupPreview *n,unsigned *parts) {
    (void)p;*parts=2;n->title_id=probed;n->split=true;n->incomplete=incomplete;return true;
}
'''
code += section(browser, "static bool quick_layered_game(", "static int shortcut(")
code += (repo / "src/layered/quick_play.inc").read_text()
code += r'''
typedef uint64_t u64;
static LfsGame game, *G=&game;
static u64 live_program_id, host, lfs_host, lfs_self, lfs_ids[512]={PREVIOUS,HOST};
static int lfs_n=2, asked_n, lfs_aspace, lfs_by_hand, lfs_srs, fit, unavailable, incompatible;
static int has(u64 d) {for(int i=0;i<lfs_n;i++) if(lfs_ids[i]==d)return 1;return 0;}
static int is_self(u64 d) {return d==G->title;}
static u64 base01(u64 d) {return (d & UINT64_C(0x00ffffffffffffff)) | UINT64_C(0x0100000000000000);}
static u64 base04(u64 d) {return (d & UINT64_C(0x00ffffffffffffff)) | UINT64_C(0x0400000000000000);}
static int listed(u64 d) {return d>>56!=4 || !has(base01(d));}
static int is_native(u64 d) {return (d>>56)==4 && !has(base01(d));}
static int is_edition(u64 d) {return (d>>56)==1 && has(base04(d));}
static int is_compat(u64 d) {return (d>>56)==1 && !is_edition(d) && base04(d)!=live_program_id;}
static u64 switch2_program(int kind,u64 game,u64 d) {
    return kind==2 && (game>>56)==4 && (d>>56)==1 && has(d) && !is_compat(d) ? base04(d) : d;
}
static int of_kind(int kind,u64 d,int strict) {
    if(incompatible && d==HOST)return 0;
    if(kind==2)return is_native(d);
    if(kind==3)return is_edition(d) || (!strict && is_compat(d));
    return 1;
}
static int allowed(u64 d,int strict) {return of_kind(G->kind,d,strict);}
static int usable(u64 d) {return !(unavailable && d==HOST);}
static int donor_fit(u64 d) {(void)d;return fit;}
static int donor_resources(u64 d,unsigned reserve,unsigned stack) {
    assert(d==host && reserve==49152 && stack==1024);
    return fit;
}
static void say(const char *s,...) {(void)s;}
static int donor_available(u64,u64);
static u64 preferred(void) {
'''
code += section(flow, "    // read_host() already resolves", "    if (G->mode == MODE_CURRENT ||")
code += r'''
    return 0;
}
#define R_FAILED(rc) ((rc)!=0)
static int nsInitialize(void) {return 0;}
static void nsExit(void) {}
static void titles_read(void) {}
static u64 read_host(void) {return has(base01(host)) ? base01(host) : host;}
static u64 folder_of(u64 id) {return id;}
static void name_and_user_of(u64 d,char *s,size_t size,LfsStartupUser *user) {
    snprintf(s,size,"%s",d==HOST?"Current":"Previous");
    if(user) *user=(LfsStartupUser){.read=1,.mode=d==HOST?1:0};
}
'''
code += '#include "layered/upstream/lfs_catalog.h"\n'
start = flow.index("int lfs_titles(")
code += flow[start:flow.index("\n}\n", start)+3]
code += r'''
int main(void) {
    Browser b={.quick_layered=true,.direct_retry_has_profile=true,.direct_launch_retry=true};
    IzLaunchError *e=&b.launch_error;
    e->stage="ExeFS"; e->title=GUEST;
    strcpy(e->path,"sdmc:/Games/test.nup");
    assert(!can_retry_layered(&b));
    e->exefs.check=IZ_EXEFS_CHECK_TOTAL;
    assert(can_retry_layered(&b));
    b.recovery_retry=true; assert(!can_retry_layered(&b)); b.recovery_retry=false;
    b.quick_layered=false; assert(!can_retry_layered(&b)); b.quick_layered=true;
    e->title=UINT64_C(0x0100000000001000); assert(!can_retry_layered(&b)); e->title=GUEST;
    e->stage="Launch request";assert(!can_retry_layered(&b));e->result=1;
    strcpy(e->path,"sdmc:/Games/../test.nup");assert(!can_retry_layered(&b));
    strcpy(e->path,"usb:/Games/test.nup");assert(!can_retry_layered(&b));
    strcpy(e->path,"sdmc:/Games/test.nup");
    assert(!mkdir("sdmc:",0700) && !mkdir("sdmc:/Games",0700));
    FILE *f=fopen(e->path,"wb"); assert(f && !fclose(f));
    retry_layered(&b,"app");assert(nup==1 && b.options_game.parts==2 && b.options_game.split);
    probed=HOST;retry_layered(&b,"app");assert(nup==1 && !can_retry_layered(&b));
    e->stage="ExeFS";probed=GUEST;incomplete=true;retry_layered(&b,"app");assert(nup==1);
    strcpy(e->path,"sdmc:/Games/folder");e->stage="Loader settings";
    assert(!mkdir(e->path,0700));retry_layered(&b,"app");assert(loose==1);
    assert(!rmdir(e->path));retry_layered(&b,"app");assert(loose==1 && !can_retry_layered(&b));
    Entry cached={.title_id=GUEST,.name="Games/folder",.loose=true};
    try_layered_once(&b,"app",&cached);assert(loose==2 && !cached.layered_only);
    cached.incomplete=true;try_layered_once(&b,"app",&cached);assert(loose==2);

    G->title=GUEST;G->kind=2;G->prefer_running=true;G->chosen=PREVIOUS;
    host=live_program_id=HOST;fit=IZ_DONOR_MEMORY_FITS;
    assert(preferred()==HOST);
    fit=IZ_DONOR_MEMORY_SMALL;assert(!preferred());fit=IZ_DONOR_MEMORY_UNKNOWN;
    unavailable=1;assert(!preferred());unavailable=0;
    incompatible=1;assert(!preferred());incompatible=0;
    G->prefer_running=false;assert(!preferred());G->prefer_running=true;
    G->title=HOST;assert(!preferred());G->title=GUEST;
    live_program_id=UINT64_C(0x0100000000001000);assert(!preferred());live_program_id=HOST;
    G->kind=1;assert(!preferred());G->kind=2;assert(preferred()==HOST);
    u64 ids[512];char names[512][80];LfsStartupUser users[512];
    LfsPreview preview={.requested_srs=49152,.requested_stack=1024};
    fit=IZ_DONOR_MEMORY_FITS;
    assert(lfs_titles(2,0,GUEST,0,0,0,0,ids,names,users,1,&preview)==1);
    assert(ids[0]==HOST && users[0].recommended && users[0].mode==1 && !strcmp(names[0],"Current"));
    assert(lfs_titles(2,0,GUEST,0,0,0,0,ids,names,users,2,&preview)==2);
    assert(ids[0]==HOST && ids[1]==PREVIOUS && !users[1].recommended && !users[1].mode);
    assert(lfs_titles(2,0,GUEST,0,0,0,HOST,ids,names,users,2,&preview)==2 && ids[0]==PREVIOUS && !users[0].recommended);
    assert(users[1].current && users[1].blocked==LFS_DONOR_REJECTED);
    fit=IZ_DONOR_MEMORY_SMALL;
    assert(lfs_titles(2,0,GUEST,0,0,0,0,ids,names,users,2,&preview)==2);
    assert(users[0].current && users[0].low_memory && !users[0].recommended);
    unavailable=1;
    assert(lfs_titles(2,0,GUEST,0,0,0,0,ids,names,users,2,&preview)==2 && users[1].blocked==LFS_DONOR_MISSING);
    assert(lfs_titles(1,0,GUEST,0,0,0,0,ids,names,NULL,2,NULL)==2 && ids[0]==PREVIOUS);
    unavailable=0;
    // Recorded 04 program with a 01 HOME record, with and without its paired entry.
    host=live_program_id=UINT64_C(0x040013c00e930000);
    lfs_ids[2]=base01(host);lfs_ids[3]=UINT64_C(0x0100000000009000);lfs_ids[4]=host;
    lfs_n=5;
    assert(lfs_titles(LFS_SWITCH1_CANDIDATES,-1,0,0,0,0,0,ids,names,NULL,512,NULL)==1);
    assert(ids[0]==lfs_ids[3]);
    for (lfs_n=4;lfs_n<=5;++lfs_n) {
        assert(lfs_titles(2,0,GUEST,0,0,0,0,ids,names,users,512,&preview)==4);
        assert(ids[0]==base01(host) && ids[1]==PREVIOUS && ids[2]==HOST && ids[3]==lfs_ids[3]);
        assert(users[0].current && users[0].family==LFS_FAMILY_EDITION);
        assert(!users[0].blocked && users[0].low_memory && !users[0].recommended);
        assert(users[3].family==LFS_FAMILY_SWITCH1 && users[3].blocked);
        fit=IZ_DONOR_MEMORY_FITS;
        assert(lfs_titles(2,0,GUEST,0,0,0,0,ids,names,users,512,&preview)==4);
        assert(ids[0]==base01(host) && users[0].recommended && !users[0].low_memory);
        fit=IZ_DONOR_MEMORY_SMALL;
    }
    lfs_n=2;
    assert(lfs_titles(2,0,GUEST,0,0,0,0,ids,names,users,512,&preview)==3);
    assert(users[2].current && users[2].blocked==LFS_DONOR_NO_RECORD);
    lfs_n=512;
    for(int i=0;i<511;i++)lfs_ids[i]=UINT64_C(0x0100000000001000)+0x1000*i;
    lfs_ids[511]=host;fit=IZ_DONOR_MEMORY_FITS;
    assert(lfs_titles(2,0,GUEST,0,0,0,0,ids,names,users,512,&preview)==512);
    assert(ids[0]==host && users[0].current && users[0].recommended);
    return 0;
}
'''
with tempfile.TemporaryDirectory() as work:
    source, exe = Path(work)/"test.c", Path(work)/"test"
    source.write_text(code)
    subprocess.run(["cc", "-std=gnu17", "-Wall", "-Wextra", "-Werror", "-Isrc",
                    "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-ffunction-sections",
                    "-fdata-sections", "-Wl,--gc-sections", source, "src/library_cache.c", "-o", exe],
                   cwd=repo, check=True)
    subprocess.run([exe], cwd=work, check=True)
print("Switch 2 one-time LayeredFS, failed Direct retry, changed files, host preference and capped donor list passed.")
