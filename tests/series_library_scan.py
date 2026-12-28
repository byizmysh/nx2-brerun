"""Run the catalog and Files controller against real directories with delayed reads."""
from pathlib import Path
import os
import shlex
import sys
import subprocess
import tempfile

root=Path(__file__).resolve().parents[1]
src=(root/"src/browser.c").read_text()
def select(start,stop):
    offset=src.index(start)
    return src[offset:src.index(stop,offset)]

adapter=r'''
#define _DEFAULT_SOURCE
#include "library_cache.h"
#include "shortcut_catalog.h"
static IzShortcut hb_entry;
static bool br_hb_read(const char *id,IzShortcut *out) {
    if (strcmp(id,hb_entry.id)) return false;
    *out=hb_entry;
    return true;
}
#include <inttypes.h>
#include <openssl/sha.h>
#include "archive_inventory.h"
#include "save_backup.h"
#include "layered/save_slot.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
typedef IzLibraryEntry Entry;
typedef long long s64;
typedef unsigned Result,FsDirEntryType;
typedef uint64_t u64;
typedef struct {int unused;} FsFileSystem;
typedef struct {DIR *handle;char path[512];} FsDir;
typedef struct {char name[256];bool directory;unsigned type;int64_t file_size;} FsDirectoryEntry;
typedef struct {pthread_t id;void (*fn)(void*);void *arg;} Thread;
typedef struct {pthread_mutex_t guard;pthread_cond_t wait;bool set;} UEvent;
#define R_VALUE(value) (value)
#define R_SUCCEEDED(value) (!(value))
#define R_FAILED(value) (!!(value))
#define IZ_SCAN_LOG "scan.txt"
#define IZ_NUP_VERSION "1.3-65"
enum {FsDirOpenMode_ReadDirs=1,FsDirOpenMode_ReadFiles=2,VIEW_LIBRARY,VIEW_FILES,VIEW_SAVES,GAME_COLUMNS=4,FILE_PAGE=10};
enum { GRID_Y=222, GRID_BOTTOM=938, TILE_HEIGHT=480, TILE_Y_GAP=18, TILE_STRIDE=TILE_HEIGHT+TILE_Y_GAP };
static const char sd_root[]="sdmc:/";
static pthread_t controller;
static atomic_bool slow, entered, clear, deny_start, fail_dir, fail_alloc;
static atomic_bool block_directory, directory_entered, block_entry, entry_entered;
static unsigned cache_reopens;
static atomic_bool slow_save_read, entered_save_read;static atomic_uint open_save_dirs;
static bool deleting;
#ifdef IZ_BRERUN_TEST_INSTALL
#define INSTALL "nx2-brerun-test"
#else
#define INSTALL "nx2-brerun"
#endif
#define TITLE_ROOT "sdmc:/switch/" INSTALL "/contents/0100123456789000"
enum {FsDirEntryType_Dir=1,FsDirEntryType_File};
static atomic_uint opens, rows, joins;
static void rest(unsigned ms) {struct timespec n={ms/1000,(ms%1000)*1000000};nanosleep(&n,NULL);}
static uint64_t armGetSystemTick(void) {
    struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000000000+t.tv_nsec;
}
#define armTicksToNs(t) (t)
static void *launch(void *p){Thread *t=p;t->fn(t->arg);return NULL;}
static Result threadCreate(Thread *t,void (*fn)(void*),void *arg,void *s,unsigned size,int pr,int core){
    (void)s;(void)size;(void)pr;(void)core;t->fn=fn;t->arg=arg;return atomic_load(&deny_start);
}
static Result threadStart(Thread *t){return pthread_create(&t->id,NULL,launch,t);}
static void threadWaitForExit(Thread *t){++joins;assert(!pthread_join(t->id,NULL));}
static void threadClose(Thread *t){(void)t;}
static void ueventCreate(UEvent *e,bool autoreset){assert(autoreset);pthread_mutex_init(&e->guard,NULL);pthread_cond_init(&e->wait,NULL);e->set=false;}
static void ueventSignal(UEvent *e){pthread_mutex_lock(&e->guard);e->set=true;pthread_cond_signal(&e->wait);pthread_mutex_unlock(&e->guard);}
#define waiterForUEvent(e) (e)
static void waitSingle(UEvent *e,uint64_t t){
    (void)t;pthread_mutex_lock(&e->guard);while(!e->set)pthread_cond_wait(&e->wait,&e->guard);e->set=false;pthread_mutex_unlock(&e->guard);
}
typedef struct {uint64_t title;char path[512];const char *stage,*reason;} IzLaunchError;
typedef struct {
    Entry *items;size_t count,capacity,selected,first,library_column,cover_warm,scan_count;
    bool library_cache_filtered,library_scan_complete, shortcuts_refresh_pending,scanning,restore_game,card_ready,exit_requested,options_from_layered;
    struct { bool hb_all; } original_global_settings;
    bool shortcut_launch,recovery_retry,nup_checking,settings_exit,transfer_refresh;
    struct {int action;} layered_work;
    int profile_launch_return;
    struct { bool active; } layered_options;
    IzLibraryFocus launch_focus;
    uint64_t return_member;
    struct {uint64_t epoch;} cover_worker;
    struct {bool wanted;unsigned recent_count,next_recent,generation;Entry key;} card;
    struct {bool offer_import;char accounts[128];} card_details;
    IzDirectBackups direct_backups;
    bool backup_queued;
    uint64_t import_offered[32];
    unsigned import_offer_next;
    struct {bool used;struct {void *pixels;} image;} covers[2];
    IzLaunchError launch_error;
    Entry options_game;
    int view,save_return_view,dialog;const char *self;uint64_t cache_generation;
    bool show_all,switch_saves_active,archive_return,content_catalog,content_options;size_t library_first;double scroll,scroll_from,scroll_to;
    char path[512],save_root[512];
    char notice[256],return_game[512],cache_dir[512],switch_keys[512],save_path[512];
    size_t *archive_indices,archive_count,archive_cursor,archive_excluded_count;
    IzArchiveExcluded *archive_excluded;
} Browser;
static bool join_path(char o[512],const char *a,const char *b){return snprintf(o,512,"%s%s%s",a,a[strlen(a)-1]=='/'?"":"/",b)<512;}
typedef int View;
enum {DIALOG_NONE,DIALOG_DELETE,DIALOG_SWITCH_SAVES=5,DIALOG_OPTIONS,DIALOG_LAUNCH_ERROR,DIALOG_ARCHIVES,DIALOG_EXTERNAL_SOURCES,DIALOG_SAVE_BACKUP};
static bool card_key_equal(const Entry *a,const Entry *b) { return a->title_id==b->title_id && !strcmp(a->name,b->name); }
enum {HidNpadButton_A=1,HidNpadButton_B=2,HidNpadButton_X=4,HidNpadButton_Y=8,HidNpadButton_Minus=16,
    HidNpadButton_L=32,HidNpadButton_R=64,HidNpadButton_Left=128,HidNpadButton_Right=256,
    HidNpadButton_StickLLeft=512,HidNpadButton_StickLRight=1024,grid_up=2048,grid_down=4096,GAME_ROWS=2};
enum {GAME_OPTION_MODS, GAME_OPTION_UPDATES, GAME_OPTION_CONTENT, NUP_INTENT_PLAY};
static bool iz_read_game_layered_launch(const char *self,uint64_t id,bool *enabled) {
    (void)self;(void)id;*enabled=false;return true;
}
static void open_nup_prepare(Browser *b,unsigned intent) {(void)b;(void)intent;abort();}
static void show_game_options_page(Browser *b,bool tools,unsigned row){(void)b;(void)tools;(void)row;abort();}
static void open_game_options(Browser *b,const Entry *e,bool opt){(void)b;(void)e;(void)opt;abort();}
static void open_diagnostics(Browser *b,bool opt){(void)b;(void)opt;abort();}
static void move(Browser *b,int n){(void)b;(void)n;abort();}
static void move_game(Browser *b,int h,int v){(void)b;(void)h;(void)v;abort();}
static bool library_game(const Browser *b){return b->view==VIEW_LIBRARY && b->count;}
static void load_library_cache(Browser *b){(void)b;++cache_reopens;}
static const char *view_path(const Browser *b){return b->view==VIEW_SAVES?b->save_path:b->view==VIEW_FILES?b->path:sd_root;}
static void notice(Browser *b,const char *s){snprintf(b->notice,sizeof b->notice,"%s",s?s:"");}
static const char *ui_label(const char *s){return s;}
static void clear_covers(Browser *b){(void)b;}
static void assert_io(void){assert(!pthread_equal(controller,pthread_self()));}
static void iz_find_import_keys(const char *self,char *dst,size_t cap){assert_io();(void)self;snprintf(dst,cap,"fixture");}
static bool iz_app_data_path(const char *self,const char *leaf,char *out,size_t cap){assert_io();(void)self;return snprintf(out,cap,"cache/%s",leaf)<(int)cap;}
static FsFileSystem *fsdevGetDeviceFileSystem(const char *name){static FsFileSystem fs;(void)name;
    if(pthread_equal(controller,pthread_self()))assert(deleting);
    return &fs;}
static Result fsFsOpenDirectory(FsFileSystem *fs,const char *path,int flags,FsDir *d){
    (void)fs;(void)flags;assert_io();++opens;assert(snprintf(d->path,sizeof d->path,"sdmc:%s",path)<(int)sizeof d->path);
    if (!strcmp(d->path,"sdmc:/browse-old/child") && atomic_load(&block_directory)) {
        atomic_store(&directory_entered,true);
        while(atomic_load(&block_directory))rest(1);
    }
    d->handle=opendir(d->path);if(d->handle && strstr(d->path,"/saves/slot-"))++open_save_dirs;
    return !d->handle;
}
static Result fsDirRead(FsDir *d,s64 *n,size_t cap,FsDirectoryEntry *dest){
    assert_io(); *n=0;
    if(!strcmp(d->path,TITLE_ROOT "/saves/slot-1/nested") && atomic_load(&slow_save_read)){
        atomic_store(&entered_save_read,true);while(atomic_load(&slow_save_read))rest(1);
    }
    if(atomic_load(&fail_dir) && strstr(d->path,"switch/nx2-relink"))return EIO;
    while ((size_t)*n<cap){struct dirent *entry=readdir(d->handle);if(!entry)break;if(entry->d_name[0]=='.')continue;
        snprintf(dest[*n].name,sizeof dest[*n].name,"%s",entry->d_name);
        dest[*n].directory=entry->d_type==DT_DIR;
        dest[*n].type=dest[*n].directory?FsDirEntryType_Dir:FsDirEntryType_File;dest[*n].file_size=10;++*n;}return 0;
}
static Result fsDirClose(FsDir *d){assert_io();if(strstr(d->path,"/saves/slot-"))--open_save_dirs;return closedir(d->handle);}
static Result fsFsGetEntryType(FsFileSystem *f,const char *p,FsDirEntryType *t){
    if(pthread_equal(controller,pthread_self()))assert(deleting);
    (void)f;char path[544];snprintf(path,sizeof path,"sdmc:%s",p);
    struct stat st;if(lstat(path,&st))return 0x202;*t=S_ISDIR(st.st_mode)?FsDirEntryType_Dir:FsDirEntryType_File;return 0;
}
static bool lfs_in_place(void){return false;}
static bool lfs_language_pending(void){return false;}
static Result fsFsDeleteFile(FsFileSystem *fs,const char *p){
    assert(fs && deleting && !atomic_load(&open_save_dirs));
    char path[544];snprintf(path,sizeof path,"sdmc:%s",p);
    assert(!strcmp(path,TITLE_ROOT "/saves/slot-2/remove.dat"));return unlink(path)!=0;
}
static Result fsFsDeleteDirectoryRecursively(FsFileSystem *fs,const char *p){(void)fs;(void)p;abort();}
static int scan_stat(const char *p,struct stat *st){assert_io();return stat(p,st);}
#define stat(p,st) scan_stat(p,st)
static bool has_extension(const char *name,const char *ext){(void)name;(void)ext;abort();}
#define IZ_SAVE_SUFFIX "/save"
static bool host_blocks_game(const Browser *b,const Entry *e){assert(b->shortcut_launch && e->nup);return false;}
static const char *display_name(const Entry *e){return e->name;}
static void show_switch2_host_required(Browser *b,const char *label){(void)b;(void)label;abort();}
static unsigned launches;
static bool queue_direct(Browser *b,const char *self,const char *p,uint64_t id,const uint64_t profile[2]){
    assert(!profile && b->shortcut_launch && self && id==1 && !strcmp(p,"sdmc:/Games/fresh.nup"));
    ++launches; b->exit_requested=true; return true;
}
static void open_layered(Browser *b,const char *self,const char *p,const Entry *e,bool opt){
    (void)b;(void)self;(void)p;(void)e;(void)opt;abort();
}
static void iz_log_launch_error(const char *self,const IzLaunchError *e){(void)self;(void)e;abort();}
static int entry_order(const void *a,const void *b){return strcmp(((const Entry*)a)->name,((const Entry*)b)->name);}
'''
entries=r'''
static void scan_entry(Browser *b,Scan *s,const FsDirectoryEntry *row){
    assert_io();++rows;
    if (atomic_load(&slow)) {
        atomic_store(&entered,true);
        while(!atomic_load(&clear))rest(1);
    }
    if (b->view==VIEW_SAVES){scan_save_entry(b,s,row);return;}
    if (b->view==VIEW_FILES) {
        if (!strcmp(s->path,"sdmc:/browse-old") && b->count && atomic_load(&block_entry)) {
            atomic_store(&entry_entered,true);
            while(atomic_load(&block_entry))rest(1);
        }
        if (!row->directory && !b->show_all && !strstr(row->name,".nup"))return;
        Entry *e=new_entry(b,s);assert(e);*e=(Entry){.directory=row->directory,.nup=!row->directory && strstr(row->name,".nup"),.title_id=1};
        strcpy(e->name,row->name);return;
    }
    if (!strstr(row->name,".nup"))return;
    Entry *e=new_entry(b,s);assert(e);*e=(Entry){.nup=true,.nup_addons=NUP_ADDONS_PRESENT,.title_id=1,.bytes=8192,.source_key=1,.art_key=1};
    assert(join_path(e->name,s->path+6,row->name));
}
'''
faults=r'''
static void *scan_calloc(size_t count,size_t size){
    if(atomic_exchange(&fail_alloc,false))return NULL;
    return calloc(count,size);
}
#define calloc scan_calloc
'''
main=r'''
static void start_review(Browser *b,Scan *s,LibraryScanWork *w){
    for(unsigned i=0;i<5000;i++){
        if(w->busy && !w->retiring && !atomic_load(&w->canceled) && atomic_load(&w->awaiting))return;
        scan_step(b,s);rest(1);
    }
    abort();
}
static void start_read(Browser *b,Scan *s){
    for(unsigned i=0;i<5000 && !atomic_load(&entered);++i){scan_step(b,s);rest(1);} assert(atomic_load(&entered));
}
static void finish(Browser *b,Scan *s){for(unsigned i=0;i<5000 && b->scanning;++i){scan_step(b,s);rest(1);}assert(!b->scanning);}
static void put(const char *p){FILE *f=fopen(p,"w");assert(f && !fclose(f));}
static void index_count(size_t wanted,uint64_t expected_generation){
    Entry *disk=NULL;size_t n=0;uint64_t generation=0;assert(iz_library_cache_read("cache",&disk,&n,&generation));
    assert(n==wanted && generation==expected_generation);free(disk);
}
static bool reject_publication(void *ctx){(void)ctx;assert(!access("cache/index.tmp",F_OK));return false;}
static void *unblock(void *p){(void)p;rest(80);atomic_store(&clear,true);return NULL;}
static void files_navigation(Browser *b,Scan *scan){
    size_t focus=5;
    select_entry(b,focus);b->scroll=b->scroll_to=42;
    Entry *library=b->items;
    char selected[512];strcpy(selected,library[focus].name);
    unsigned joined=joins;
    uint64_t generation=b->cache_generation;
    strcpy(b->path,"sdmc:/browse-old");
    atomic_store(&block_entry,true);
    switch_view(b,scan,VIEW_FILES);
    for(unsigned i=0;i<5000 && (!atomic_load(&entry_entered)||!b->count);++i){scan_step(b,scan);rest(1);}
    assert(atomic_load(&entry_entered) && b->count==1 && b->scanning);
    char first[512];strcpy(first,b->items[0].name);
    uint64_t tick=armGetSystemTick();
    for(unsigned i=0;i<10000;++i)scan_step(b,scan);
    const double poll_ms=(armGetSystemTick()-tick)/1.e6;
    assert(poll_ms<500 && !strcmp(first,b->items[0].name));
    atomic_store(&block_entry,false);
    finish(b,scan);
    assert(b->count==3 && !strcmp(b->items[b->selected].name,first));
    b->content_catalog=false;open_archives(b);assert(b->archive_count==2);
    b->archive_cursor=1;
    const IzArchiveExcluded *excluded;
    char archive_path[512];strcpy(archive_path,archive_entry(b,1,&excluded)->name);assert(!excluded);
    atomic_store(&block_entry,true);atomic_store(&entry_entered,false);
    assert(update_archives(b,scan,HidNpadButton_X) && b->count==3);
    for(unsigned i=0;i<5000 && !atomic_load(&entry_entered);++i){scan_step(b,scan);rest(1);}
    assert(atomic_load(&entry_entered));
    for(unsigned i=0;i<1000;++i){scan_step(b,scan);assert(b->count==3 && b->archive_count==2);}
    atomic_store(&block_entry,false);finish(b,scan);
    assert(b->dialog==DIALOG_ARCHIVES && b->archive_count==2);
    assert(!strcmp(archive_entry(b,b->archive_cursor,&excluded)->name,archive_path) && !excluded);
    assert(update_archives(b,scan,HidNpadButton_A) && b->view==VIEW_FILES && b->dialog==DIALOG_NONE);
    assert(!strcmp(b->path,"sdmc:/browse-old"));finish(b,scan);
    assert(!find_game(b->items,b->count,"hidden.txt"));
    const Entry *child=find_game(b->items,b->count,"child");assert(child && child->directory);
    select_entry(b,child-b->items);
    atomic_store(&block_directory,true);
    assert(open_entry(b,scan,b->self));
    for(unsigned i=0;i<5000 && !atomic_load(&directory_entered);++i){scan_step(b,scan);rest(1);}
    assert(atomic_load(&directory_entered) && b->count==0 && b->scanning);
    tick=armGetSystemTick();
    back(b,scan);assert(!strcmp(b->path,"sdmc:/browse-old"));
    back(b,scan);assert(!strcmp(b->path,sd_root));
    back(b,scan);
    assert(b->view==VIEW_LIBRARY && b->items==library && b->selected==focus &&
        !strcmp(b->items[focus].name,selected) && b->scroll==42 && !cache_reopens);
    // Re-enter Files, then replace the queued path/filter while the old open is still blocked.
    switch_view(b,scan,VIEW_FILES);
    strcpy(b->path,"sdmc:/browse-new");scan_begin(b,scan);
    b->show_all=true;scan_begin(b,scan);
    for(unsigned i=0;i<10000;++i){scan_step(b,scan);assert(!b->count);}
    const double navigate_ms=(armGetSystemTick()-tick)/1.e6;
    assert(navigate_ms<500 && joined==joins && !cache_reopens);
    atomic_store(&block_directory,false);
    finish(b,scan);assert(b->count==2 && !strcmp(b->items[0].name,"alpha.nup") &&
        !strcmp(b->items[1].name,"notes.txt") && b->cache_generation==generation);
    b->show_all=false;scan_begin(b,scan);finish(b,scan);
    assert(b->count==1 && !strcmp(b->items[0].name,"alpha.nup"));
    switch_view(b,scan,VIEW_LIBRARY);
    assert(b->items==library && b->selected==focus && !cache_reopens);
    select_entry(b,1);strcpy(selected,b->items[1].name);
    finish(b,scan);assert(!strcmp(b->items[b->selected].name,selected) && b->cache_generation==generation);
    printf("Files: 10,000 polls behind a blocked entry %.3f ms; back/open/filter plus 10,000 polls behind a blocked directory %.3f ms; index reopens %u.\n",poll_ms,navigate_ms,cache_reopens);
}
static void save_navigation(Browser *b,Scan *scan){
    Entry *library=b->items;size_t focus=b->selected;unsigned joined=joins;
    uint64_t generation=b->cache_generation;
    b->dialog=DIALOG_NONE;b->switch_saves_active=true;b->save_return_view=VIEW_LIBRARY;
    strcpy(b->save_root,TITLE_ROOT "/saves/slot-1");strcpy(b->save_path,b->save_root);
    switch_view(b,scan,VIEW_SAVES);finish(b,scan);assert(b->count==2);
    const Entry *child=find_game(b->items,b->count,"nested");assert(child && child->directory);
    select_entry(b,child-b->items);atomic_store(&slow_save_read,true);
    assert(browse(b,scan,b->self,HidNpadButton_A));
    for(unsigned i=0;i<5000 && !atomic_load(&entered_save_read);++i){scan_step(b,scan);rest(1);}
    assert(atomic_load(&entered_save_read) && !b->count && b->scanning && atomic_load(&open_save_dirs)==1);
    uint64_t t=armGetSystemTick();
    assert(browse(b,scan,b->self,HidNpadButton_Y) && b->dialog==DIALOG_NONE);
    for(unsigned i=0;i<10000;++i)scan_step(b,scan);
    assert(browse(b,scan,b->self,HidNpadButton_B) && !strcmp(b->save_path,b->save_root));
    assert(browse(b,scan,b->self,HidNpadButton_B) && b->view==VIEW_LIBRARY && b->dialog==DIALOG_SWITCH_SAVES);
    assert(b->items==library && b->selected==focus && !cache_reopens && joined==joins);
    // Pick a different slot while the old directory remains blocked.
    b->dialog=DIALOG_NONE;strcpy(b->save_root,TITLE_ROOT "/saves/slot-2");strcpy(b->save_path,b->save_root);
    switch_view(b,scan,VIEW_SAVES);
    for(unsigned i=0;i<10000;++i){scan_step(b,scan);assert(!b->count);}
    assert(browse(b,scan,b->self,HidNpadButton_Y) && b->dialog==DIALOG_NONE);
    const double ms=(armGetSystemTick()-t)/1.e6;assert(ms<500 && joined==joins);
    atomic_store(&slow_save_read,false);
    finish(b,scan);assert(!atomic_load(&open_save_dirs) && b->count==2 && !strcmp(b->items[0].name,"only-" INSTALL));
    assert(!strcmp(b->items[1].name,"remove.dat") && b->cache_generation==generation);
    select_entry(b,1);
    assert(browse(b,scan,b->self,HidNpadButton_Y) && b->dialog==DIALOG_DELETE);
    // Type changed after opening the confirmation. The directory is preserved.
    const char *target=TITLE_ROOT "/saves/slot-2/remove.dat";
    assert(!unlink(target) && !mkdir(target,0700));
    deleting=true;delete_save(b,scan);deleting=false;assert(strstr(b->notice,"no longer available"));
    assert(!rmdir(target));put(target);finish(b,scan);select_entry(b,1);
    assert(browse(b,scan,b->self,HidNpadButton_Y) && b->dialog==DIALOG_DELETE);
    deleting=true;delete_save(b,scan);deleting=false;finish(b,scan);
    assert(b->count==1 && !strcmp(b->items[0].name,"only-" INSTALL) && access(target,F_OK));
    assert(!access(TITLE_ROOT "/saves/slot-1/nested/stale.dat",F_OK));
    strcpy(b->save_path,TITLE_ROOT "/saves/slot-2/missing");scan_begin(b,scan);finish(b,scan);assert(!b->count);
    // A changed root or LayeredFS mode must not make an old path browsable.
    strcpy(b->save_path,TITLE_ROOT "/saves/slot-1");scan_begin(b,scan);finish(b,scan);assert(!b->count);
    strcpy(b->save_path,b->save_root);b->switch_saves_active=false;scan_begin(b,scan);finish(b,scan);assert(!b->count);
    strcpy(b->save_root,TITLE_ROOT "/saves/direct/slot-1");strcpy(b->save_path,b->save_root);scan_begin(b,scan);finish(b,scan);
    assert(b->count==1 && !strcmp(b->items[0].name,"direct.dat"));
    assert(browse(b,scan,b->self,HidNpadButton_B) && b->view==VIEW_LIBRARY && b->dialog==DIALOG_OPTIONS);
    assert(b->items==library && b->selected==focus && !cache_reopens && b->cache_generation==generation);
    printf("Saved folders: two back presses, slot change and 20,000 polls while directory read blocked %.3f ms; correct target after confirmation.\n",ms);
}
int main(void){
    controller=pthread_self();
    Browser b={.view=VIEW_LIBRARY,.count=1,.capacity=1,.self="fixture"};
    b.items=calloc(1,sizeof *b.items);assert(b.items);strcpy(b.items[0].name,"Games/a.nup");b.items[0].nup=true;
    strcpy(b.cache_dir,"cache");
    LibraryScanWork w={0};Scan scan={.coordinator=&w};
    atomic_store(&slow,true);scan_begin(&b,&scan);start_read(&b,&scan);
    uint64_t tick=armGetSystemTick();
    for(unsigned i=0;i<10000;++i)assert(!scan_step(&b,&scan));
    const double poll_ms=(armGetSystemTick()-tick)/1.e6;
    assert(poll_ms<500 && !joins && b.count==1 && b.scanning);
    printf("10,000 polls while the filesystem call was blocked: %.3f ms total.\n",poll_ms);
    assert(!rename("sdmc:/Games/a.nup","sdmc:/Games/fresh.nup"));
    scan_begin(&b,&scan);assert(!joins);
    atomic_store(&clear,true);atomic_store(&slow,false);
    finish(&b,&scan);assert(b.count==8 && b.cache_generation==1 && !joins);index_count(8,1);
    assert(!find_game(b.items,b.count,"Games/a.nup") && find_game(b.items,b.count,"switch/nx2-relink/h.nup"));
    assert(opens>=8 && !strcmp(b.switch_keys,"fixture"));
    b.content_catalog=true;
    open_archives(&b);
    assert(b.archive_count==b.count);
    b.archive_cursor=b.archive_count-1;
    const IzArchiveExcluded *excluded;
    char archive_path[512];strcpy(archive_path,archive_entry(&b,b.archive_cursor,&excluded)->name);
    assert(!excluded);
    assert(update_archives(&b,&scan,HidNpadButton_X) && b.dialog==DIALOG_ARCHIVES && b.scanning);
    const size_t last=b.archive_cursor;
    assert(update_archives(&b,&scan,grid_up) && b.archive_cursor==last-1 && b.dialog==DIALOG_ARCHIVES);
    assert(update_archives(&b,&scan,grid_down) && b.archive_cursor==last);
    for(unsigned i=0;i<5000 && b.scanning;++i){
        assert(b.dialog==DIALOG_ARCHIVES);
        poll_archives_scan(&b,&scan,false,true,0);
        rest(1);
    }
    assert(!b.scanning && b.dialog==DIALOG_ARCHIVES);
    assert(!strcmp(archive_entry(&b,b.archive_cursor,&excluded)->name,archive_path) && !excluded);
    b.content_catalog=false;
    b.dialog=DIALOG_NONE;free(b.archive_indices);b.archive_indices=NULL;b.archive_count=0;
    size_t focus=6;char selected[512];strcpy(selected,b.items[focus].name);b.selected=focus;
    scan_begin(&b,&scan);start_review(&b,&scan,&w);
    put("sdmc:/Games/new.nup");scan_begin(&b,&scan);finish(&b,&scan);
    assert(b.count==9 && !strcmp(b.items[b.selected].name,selected));index_count(9,2);
    uint64_t generation=b.cache_generation;
    assert(!iz_library_cache_write_checked("cache",b.items,1,&generation,reject_publication,NULL));
    assert(generation==2 && access("cache/index.tmp",F_OK));index_count(9,2);
    atomic_store(&fail_dir,true);scan_begin(&b,&scan);finish(&b,&scan);
    assert(b.count==9 && strstr(b.notice,"scanned"));index_count(9,2);
    atomic_store(&fail_dir,false);
    scan_begin(&b,&scan);start_review(&b,&scan,&w);
    b.view=VIEW_FILES;strcpy(b.path,sd_root);scan_begin(&b,&scan);
    assert(b.count==0 && !joins);index_count(9,2);
    b.view=VIEW_LIBRARY;free(b.items);b.items=NULL;
    assert(iz_library_cache_read("cache",&b.items,&b.count,&b.cache_generation));b.capacity=b.count;
    scan_begin(&b,&scan);finish(&b,&scan);assert(b.count==9);
    atomic_store(&fail_alloc,true);scan_begin(&b,&scan);finish(&b,&scan);assert(b.count==9 && strstr(b.notice,"retry"));
    atomic_store(&entered,false);atomic_store(&clear,false);atomic_store(&slow,true);
    scan_begin(&b,&scan);start_read(&b,&scan);
    unsigned before=rows;pthread_t release;assert(!pthread_create(&release,NULL,unblock,NULL));
    tick=armGetSystemTick();stop_library_scan(&b,&w);assert(!pthread_join(release,NULL));
    const double join_ms=(armGetSystemTick()-tick)/1.e6;
    assert(rows==before && joins==1 && join_ms>=50);index_count(9,2);
    printf("Shutdown with an 80 ms outstanding read: %.1f ms; subsequent rows read: %u.\n",join_ms,rows-before);
    assert(!unlink("sdmc:/Games/new.nup"));  // explicit deletion proceeds after the old reader is closed
    atomic_store(&slow,false);atomic_store(&deny_start,true);
    scan_begin(&b,&scan);assert(scan_step(&b,&scan) && !b.scanning && strstr(b.notice,"retry") && b.count==9);
    atomic_store(&deny_start,false);scan_begin(&b,&scan);finish(&b,&scan);assert(b.count==8);
    assert(!find_game(b.items,b.count,"Games/new.nup"));files_navigation(&b,&scan);save_navigation(&b,&scan);stop_library_scan(&b,&w);
    free(b.items);free(b.archive_excluded);free(b.archive_indices);
    b=(Browser){.view=VIEW_LIBRARY,.self="fixture",.cache_generation=b.cache_generation};
    index_count(8,b.cache_generation);
    strcpy(b.cache_dir,"cache");
    const unsigned dirs_before=opens, reads_before=rows;
    strcpy(w.shortcut_path,"Games/fresh.nup");
    scan_begin(&b,&scan);finish(&b,&scan);
    assert(b.count==1 && !strcmp(b.items->name,"Games/fresh.nup"));
    assert(!w.shortcut_path[0] && !b.library_scan_complete && !b.shortcuts_refresh_pending);
    assert(opens==dirs_before && rows==reads_before+1);
    strcpy(w.shortcut_path,"Games/missing.nup");
    scan_begin(&b,&scan);finish(&b,&scan);assert(!b.count && !w.shortcut_path[0]);
    strcpy(w.shortcut_path,"Games/../Games/fresh.nup");
    scan_begin(&b,&scan);finish(&b,&scan);assert(!b.count);
    assert(opens==dirs_before && rows==reads_before+1);
    index_count(8,b.cache_generation);
    scan_begin(&b,&scan);finish(&b,&scan);
    assert(b.count==8 && b.library_scan_complete && b.shortcuts_refresh_pending);
    stop_library_scan(&b,&w);
    free(b.items);free(b.archive_excluded);
    puts("Shortcut probe read one file, opened no library folders and kept the full index intact.");
    test_shortcut_start();
}
'''
shortcuts=(root/"src/shortcut_browser.inc").read_text().split("static void set_detail_list(")[0]
launch=(root/"src/shortcut_start.inc").read_text().split("static const Cover *draw_shortcut_start(")[0]
support=r'''
typedef int NetworkTransfer;
enum {DIALOG_NUP_PREPARE=40, DIALOG_LAYERED_WAIT, LAYERED_RESTORE, LAYERED_RETURN_SNAPSHOT,
    LAYERED_RETURN_CHOICES,LAYERED_OPEN,LAYERED_DONORS,LAYERED_PREVIEW,LAYERED_LAUNCH,
    GAME_OPTION_IZ2S,HidNpadButton_Plus=8192};
static bool game_option_available(const Entry *e,int option){
    return option==GAME_OPTION_IZ2S && e->title_id && !e->needs_exefs && !e->incomplete;
}
static bool update_dialog(Browser *b,Scan *s,NetworkTransfer *net,const char *self,u64 keys) {
    assert(!keys && s && !net && self && b->layered_work.action==LAYERED_RESTORE);
    b->dialog=DIALOG_NONE; b->transfer_refresh=true; return true;
}
#define sha256CalculateHash(dst,src,n) SHA256((const unsigned char*)(src),n,dst)
'''
settings=(root/"src/settings.c").read_text()
save_path=settings[settings.index("static bool save_component("):settings.index("enum { CONFIG_LINE")]
save_rows=select("static void scan_entry(","    if (!join_path(path, scan->path, row->name))").replace("static void scan_entry(","static void scan_save_entry(")+"(void)library;}\n"
code=(adapter+save_path+select("static size_t game_rows(", "static const char *view_path(")
      +select("static size_t grid_max(", "static void draw_game_grid(")
      +select("static void open_archives(", "static bool settings_dirty(").replace("#endif\n", "")
      +select("typedef struct PendingFolder","static void load_library_cache(")
      +select("static void merge_layered_cards(","static bool scan_switch1_archive(")
      +save_rows+entries+faults+select("static bool scan_step_io(","static void move(Browser")
      +select("static void switch_view(","static bool add_switch_save_folder(")
      +select("static void delete_save(","static bool delete_layered_romfs(")
      +select("static bool game_is_switch2(","static bool host_blocks_game(")
      +select("static void back(",'\n#include "library_performance.h"')
      +select("static bool update_archives(","static bool update_launch_error(")
      +support+shortcuts+launch+(root/"tests/shortcut_start.c").read_text()+main)
with tempfile.TemporaryDirectory() as temp:
    tmp=Path(temp); (tmp/"scanner.c").write_text(code)
    for edition in ("nx2-brerun","nx2-brerun-test"):
        card=tmp/edition; (card/"cache").mkdir(parents=True)
        for i,leaf in enumerate(("Games","nx2-relink","iz2s/modules/"+edition,edition+"/games",
                                 "nx2","switch/"+edition,"switch/nx2-relink")):
            d=card/"sdmc:"/leaf;d.mkdir(parents=True,exist_ok=True);(d/(chr(97+i+(i>=3))+".nup")).touch()
        (card/"sdmc:/Games/d.nup").touch()
        for sub,leaves in (("browse-old/child",("stale.nup",)),("browse-old",("zeta.nup","beta.nup","hidden.txt")),
                           ("browse-new",("notes.txt","alpha.nup"))):
            d=card/"sdmc:"/sub;d.mkdir(parents=True,exist_ok=True)
            for name in leaves: (d/name).touch()
        for install in ("nx2-brerun","nx2-brerun-test"):
            title=card/"sdmc:/switch"/install/"contents/0100123456789000"
            for sub,leaves in (("saves/direct/slot-1",("direct.dat",)),("saves/slot-1/nested",("stale.dat",)),
                               ("saves/slot-1",("local.dat",)),("saves/slot-2",("only-"+install,"remove.dat"))):
                d=title/sub;d.mkdir(parents=True,exist_ok=True)
                for name in leaves: (d/name).touch()
        flags=["-DIZ_BRERUN_TEST_INSTALL"] if edition.endswith("-test") else []
        subprocess.run([os.environ.get("CC","cc"), "-O2", *shlex.split(os.environ.get("CFLAGS","")), *flags,"-std=gnu17","-pthread","-Wall","-Wextra","-Werror","-Wno-unused-function",
                    "-ffunction-sections","-fdata-sections","-Isrc",tmp/"scanner.c","src/library_cache.c","src/archive_inventory.c","src/switch_archive.c",
                    "src/shortcut_catalog.c",'-DIZ_SHORTCUT_ROOT="shortcuts"',"-lcrypto",
                    "-Wl,--gc-sections","-o",tmp/"scan"],cwd=root,check=True)
        subprocess.run([tmp/"scan"],cwd=card,check=True,timeout=20)
print("Library, Files, and Saved Data passed blocked reads, directory navigation, partial lists, stale results, focus, filtering, retries and shutdown.")
subprocess.run([sys.executable,root/"tests/prepared_romfs_title.py"],cwd=root,check=True)
