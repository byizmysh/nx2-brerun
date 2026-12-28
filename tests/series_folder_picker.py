#!/usr/bin/env python3
"""Run the real folder picker against a delayed, disposable SD tree."""
import subprocess
import tempfile
from pathlib import Path

repo = Path(__file__).resolve().parents[1]
case = r'''
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <unistd.h>
#include "library_cache.h"
typedef unsigned long long u64;
typedef struct {int dialog;char draft_folder[224];bool folder_changed;} Browser;
enum {DIALOG_GLOBAL_SETTINGS=999,HidNpadButton_A=1,HidNpadButton_B=2,HidNpadButton_X=4,HidNpadButton_Y=8,HidNpadButton_Up=16,HidNpadButton_Down=32,HidNpadButton_L=64,HidNpadButton_R=128,HidNpadButton_StickLUp=256,HidNpadButton_StickLDown=512};
typedef int Result;
typedef struct { void (*fn)(void*); pthread_t id; } Thread;
static bool fail_start;
static atomic_bool entered,block;
static pthread_t main_thread;
static void *run(void *arg) { ((Thread*)arg)->fn(NULL); return NULL; }
#define R_SUCCEEDED(r) (!(r))
#define R_FAILED(r) (r)
#define threadCreate(t,f,...) ((t)->fn=f, 0)
#define threadStart(t) (fail_start ? 1 : pthread_create(&(t)->id,NULL,run,t))
#define threadClose(t) ((void)0)
#define threadWaitForExit(t) assert(!pthread_join((t)->id,NULL))
static DIR *delayed(const char *p) {
    assert(!pthread_equal(main_thread,pthread_self()));
    atomic_store(&entered,true);
    while (atomic_load(&block)) usleep(100);
    return opendir(p);
}
#define opendir delayed
#define game_menu_page(...)
#define game_menu_icon_row(...)
#define text(x,y,s,...) ((void)(s))
#include "library_folder_ui.inc"
static void finish(void) {
    for(int i=0; i<10000 && folder_reader.active; ++i) {
        folder_poll();
        usleep(100);
    }
    assert(!folder_reader.active && !folder_select.busy);
    folder_draw();
}
int main(void){
    Browser b={0};
    main_thread=pthread_self();
    const char *self="sdmc:/switch/nx2-brerun/nx2-brerun.nro";
    assert(br_library_extra_load(self) && !*br_library_extra_root());
    strcpy(folder_select.path,"sdmc:/Test");
    folder_read();finish();
    assert(folder_select.list.count==11);
    folder_focus(7);
    folder_input(&b,HidNpadButton_R);assert(folder_select.row==10);
    folder_input(&b,HidNpadButton_L);assert(folder_select.row==7);
    folder_input(&b,HidNpadButton_X);
    assert(b.dialog==DIALOG_GLOBAL_SETTINGS && b.folder_changed && !strcmp(b.draft_folder,"Test"));
    assert(br_library_extra_load(self) && !*br_library_extra_root());
    assert(!br_library_extra_save(self,b.draft_folder));
    b.dialog=0;folder_input(&b,HidNpadButton_Y);
    assert(b.folder_changed && !*b.draft_folder && !strcmp(br_library_extra_root(),"Test"));
    strcpy(folder_select.path,"sdmc:/Large");
    folder_read();finish();
    assert(folder_select.list.count==600 && !strcmp(folder_select.list.dirs[599],"Dir599"));
    folder_focus(599);
    entered=false;block=true;
    folder_input(&b,HidNpadButton_A);
    while(!entered) usleep(100);
    assert(folder_select.busy && !folder_poll());
    assert(!folder_input(&b,HidNpadButton_X));
    folder_input(&b,HidNpadButton_B);
    assert(!strcmp(folder_select.path,"sdmc:/Large"));
    block=false;finish();
    assert(folder_select.list.count==600);
    fail_start=true;
    folder_read();finish();
    assert(folder_select.list.error && !folder_input(&b,HidNpadButton_X));
    fail_start=false;folder_read();folder_finish();
    assert(!folder_reader.active && !folder_select.list.dirs && !folder_reader.next.dirs);
    puts("PASS background scan, 600 directories, L/R restoration, draft, cancel, retry, startup failure and shutdown");
}
'''
with tempfile.TemporaryDirectory() as d:
    root=Path(d)
    for name,count in [('Large',600),('Test',11)]:
        for i in reversed(range(count)):
            (root/'sdmc:'/name/f'Dir{i:03d}').mkdir(parents=True)
    (root/'picker.c').write_text(case)
    subprocess.run(['cc','-std=gnu17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-no-pie',
                    '-ffunction-sections','-fdata-sections','-Isrc',root/'picker.c','src/library_cache.c',
                    'src/settings.c','src/archive_inventory.c','-Wl,--gc-sections','-pthread','-o',root/'picker'],
                    cwd=repo,check=True)
    subprocess.run([root/'picker'],cwd=root,check=True,timeout=10)
