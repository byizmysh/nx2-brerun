"""Run the catalog and Files controller against real directories with delayed reads."""
from pathlib import Path
import os
import shlex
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
typedef struct {int unused;} FsFileSystem;
typedef struct {DIR *handle;char path[512];} FsDir;
typedef struct {char name[256];bool directory;} FsDirectoryEntry;
typedef struct {pthread_t id;void (*fn)(void*);void *arg;} Thread;
typedef struct {pthread_mutex_t guard;pthread_cond_t wait;bool set;} UEvent;
#define R_VALUE(value) (value)
#define R_SUCCEEDED(value) (!(value))
#define R_FAILED(value) (!!(value))
#define IZ_SCAN_LOG "scan.txt"
#define IZ_NUP_VERSION "fixture"
enum {FsDirOpenMode_ReadDirs=1,FsDirOpenMode_ReadFiles=2,VIEW_LIBRARY,VIEW_FILES,VIEW_SAVES,GAME_COLUMNS=4,FILE_PAGE=10};
static const char sd_root[]="sdmc:/";
static pthread_t controller;
static atomic_bool slow, entered, clear, deny_start, fail_dir, fail_alloc;
static atomic_bool block_directory, directory_entered, block_entry, entry_entered;
static unsigned cache_reopens;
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
    bool library_cache_filtered,scanning,restore_game,card_ready;
    struct {uint64_t epoch;} cover_worker;
    struct {bool wanted;unsigned recent_count,next_recent,generation;} card;
    struct {bool used;struct {void *pixels;} image;} covers[2];
    IzLaunchError launch_error;
    int view,save_return_view,dialog;const char *self;uint64_t cache_generation;
    bool show_all,switch_saves_active;size_t library_first;double scroll,scroll_to;
    char path[512],save_root[512];
    char notice[256],return_game[512],cache_dir[512],switch_keys[512],save_path[512];
} Browser;
static bool join_path(char o[512],const char *a,const char *b){return snprintf(o,512,"%s%s%s",a,a[strlen(a)-1]=='/'?"":"/",b)<512;}
typedef int View;
enum {DIALOG_SWITCH_SAVES=5,DIALOG_OPTIONS,DIALOG_LAUNCH_ERROR};
static bool library_game(const Browser *b){return b->view==VIEW_LIBRARY && b->count;}
static void load_library_cache(Browser *b){(void)b;++cache_reopens;}
static const char *view_path(const Browser *b){return b->view==VIEW_FILES?b->path:sd_root;}
static void notice(Browser *b,const char *s){snprintf(b->notice,sizeof b->notice,"%s",s?s:"");}
static const char *ui_label(const char *s){return s;}
static void clear_covers(Browser *b){(void)b;}
static void assert_io(void){assert(!pthread_equal(controller,pthread_self()));}
static void iz_find_import_keys(const char *self,char *dst,size_t cap){assert_io();(void)self;snprintf(dst,cap,"fixture");}
static bool iz_app_data_path(const char *self,const char *leaf,char *out,size_t cap){assert_io();(void)self;return snprintf(out,cap,"cache/%s",leaf)<(int)cap;}
static FsFileSystem *fsdevGetDeviceFileSystem(const char *name){static FsFileSystem fs;(void)name;
    assert_io();return &fs;}
static Result fsFsOpenDirectory(FsFileSystem *fs,const char *path,int flags,FsDir *d){
    (void)fs;(void)flags;assert_io();++opens;assert(snprintf(d->path,sizeof d->path,"sdmc:%s",path)<(int)sizeof d->path);
    if (!strcmp(d->path,"sdmc:/browse-old/child") && atomic_load(&block_directory)) {
        atomic_store(&directory_entered,true);
        while(atomic_load(&block_directory))rest(1);
    }
    d->handle=opendir(d->path);return !d->handle;
}
static Result fsDirRead(FsDir *d,s64 *n,size_t cap,FsDirectoryEntry *dest){
    assert_io(); *n=0;
    if(atomic_load(&fail_dir) && strstr(d->path,"switch/nx2-relink"))return EIO;
    while ((size_t)*n<cap){struct dirent *entry=readdir(d->handle);if(!entry)break;if(entry->d_name[0]=='.')continue;
        snprintf(dest[*n].name,sizeof dest[*n].name,"%s",entry->d_name);
        dest[*n].directory=entry->d_type==DT_DIR;++*n;}return 0;
}
static Result fsDirClose(FsDir *d){assert_io();return closedir(d->handle);}
static Result fsFsGetEntryType(FsFileSystem *f,const char *p,FsDirEntryType *t){
    assert_io();(void)f;(void)t;char path[544];snprintf(path,sizeof path,"sdmc:%s",p);struct stat st;return stat(path,&st)?0x202:0;
}
static bool iz_save_child_path(const char *root,const char *parent,const char *name,bool mode,char *out,size_t cap){
    (void)root;(void)mode;(void)cap;return join_path(out,parent,name);
}
static bool host_blocks_game(const Browser *b,const Entry *e){(void)b;(void)e;abort();}
static const char *display_name(const Entry *e){return e->name;}
static void show_switch2_host_required(Browser *b,const char *label){(void)b;(void)label;abort();}
static bool queue_direct(Browser *b,const char *self,const char *p,uint64_t id){
    (void)b;(void)self;(void)p;(void)id;abort();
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
    if (b->view==VIEW_FILES) {
        if (!strcmp(s->path,"sdmc:/browse-old") && b->count && atomic_load(&block_entry)) {
            atomic_store(&entry_entered,true);
            while(atomic_load(&block_entry))rest(1);
        }
        if (!row->directory && !b->show_all && !strstr(row->name,".nup"))return;
        Entry *e=new_entry(b,s);assert(e);*e=(Entry){.directory=row->directory};
        strcpy(e->name,row->name);return;
    }
    if (!strstr(row->name,".nup"))return;
    Entry *e=new_entry(b,s);assert(e);*e=(Entry){.nup=true,.bytes=8192,.source_key=1,.art_key=1};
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
    assert(!find_game(b.items,b.count,"Games/new.nup"));files_navigation(&b,&scan);stop_library_scan(&b,&w);
    free(b.items);
}
'''
code=(adapter+select("typedef struct PendingFolder","static void load_library_cache(")
      +select("static void merge_layered_cards(","static bool scan_switch1_archive(")
      +entries+faults+select("static bool scan_step_io(","static void move(Browser")
      +select("static void switch_view(","static bool add_switch_save_folder(")
      +select("static void back(","static bool browse(")+main)
with tempfile.TemporaryDirectory() as temp:
    tmp=Path(temp); (tmp/"scanner.c").write_text(code)
    for edition in ("nx2-brerun","nx2-brerun-test"):
        card=tmp/edition; (card/"cache").mkdir(parents=True)
        for i,leaf in enumerate(("Games","nx2-relink","iz2s/modules/"+edition,"nx2-flow/games",edition+"/games",
                                 "nx2","switch/"+edition,"switch/nx2-relink")):
            d=card/"sdmc:"/leaf;d.mkdir(parents=True,exist_ok=True);(d/(chr(97+i)+".nup")).touch()
        for sub,leaves in (("browse-old/child",("stale.nup",)),("browse-old",("zeta.nup","beta.nup","hidden.txt")),
                           ("browse-new",("notes.txt","alpha.nup"))):
            d=card/"sdmc:"/sub;d.mkdir(parents=True,exist_ok=True)
            for name in leaves: (d/name).touch()
        flags=["-DIZ_BRERUN_TEST_INSTALL"] if edition.endswith("-test") else []
        subprocess.run([os.environ.get("CC","cc"), "-O2", *shlex.split(os.environ.get("CFLAGS","")), *flags,"-std=gnu17","-pthread","-Wall","-Wextra","-Werror","-Wno-unused-function",
                    "-ffunction-sections","-fdata-sections","-Isrc",tmp/"scanner.c","src/library_cache.c","src/switch_archive.c",
                    "-Wl,--gc-sections","-o",tmp/"scan"],cwd=root,check=True)
        subprocess.run([tmp/"scan"],cwd=card,check=True,timeout=20)
print("Library and Files passed blocked reads, directory navigation, partial lists, stale results, focus, filtering, retries and shutdown.")
