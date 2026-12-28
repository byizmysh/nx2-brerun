#!/usr/bin/env python3
"""Exercise the real presentation database and image decoder without console or network."""
from pathlib import Path
import tempfile, subprocess, os
from PIL import Image

repo=Path(__file__).resolve().parents[1]
src=repo/'src'
stb=os.environ.get('IZ2S_STB_INCLUDE',repo.parents[2]/'modules/kaihen-sd-loader/vendor/seedswap/seedswap/source/vendor')
case=r'''
#include "library_cards.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
// FAT-style publication and a simulated failure of the final rename.
#include <errno.h>
static int fail_publish, fail_sync;
extern int __real_fsync(int);
int __wrap_fsync(int fd) {
    if (fail_sync) { errno=EIO; return -1; }
    return __real_fsync(fd);
}
extern int __real_rename(const char*,const char*);
int __wrap_rename(const char *from,const char *to) {
    struct stat s;
    if (strstr(from,"/art.part") && fail_publish) { errno=EIO; return -1; }
    if (!lstat(to,&s)) { errno=EEXIST; return -1; }
    return __real_rename(from,to);
}
int main(void) {
    char code[6]={0};
    const char list[]="01234 = Game +\nAAACA = GAME\r\nAB123 = Last";
    assert(br_card_find(code,"Game",list,sizeof list-1) && !strcmp(code,"AAACA"));
    assert(br_card_find(code,"Last",list,sizeof list-1) && !strcmp(code,"AB123"));
    assert(!br_card_find(code,"Gam",list,sizeof list-1) && !br_card_find(code,"game",list,4000000));
    const char editions[]="AAACA = Game\nbb200 = GAME\n";
    const char repeated[]="AAACA = Game\naaaca = GAME\n";
    assert(!br_card_find(code,"Game",editions,sizeof editions-1) && !strcmp(code,"AB123"));
    assert(br_card_find(code,"Game",repeated,sizeof repeated-1) && !strcmp(code,"AAACA"));
    assert(!br_card_code(code,"../01") && !br_card_code(code,"123456"));
    assert(br_card_code(code,"abc01") && !strcmp(code,"ABC01"));
    assert(!br_card_label("\xc0\x80",3) && !br_card_label("\xf0\x80",3) && !br_card_label("\xed\xa0\x80",4));
    assert(!br_card_label("a\nb",4) && !br_card_label("abcd",4));
    BrCards c={0};
    assert(br_cards_open(&c,"cards"));
    unsigned char buf[32768];
    FILE *f=fopen("art.png","rb"); assert(f);
    size_t n=fread(buf,1,sizeof buf,f); fclose(f);
    uint64_t key=br_card_import(c.dir,buf,n);
    assert(key && !br_card_import(c.dir,buf,4) && !br_card_import(c.dir,buf,COVER_BYTES_LIMIT+1));
    assert(br_card_import(c.dir,buf,n)==key);
    Cover art={0};
    assert(br_card_image(c.dir,key,&art) && art.width==512 && art.height>0);
    cover_clear(&art);
    char file[128];
    snprintf(file,sizeof file,"cards/art-%016llx.img",(unsigned long long)key);
    assert(!truncate(file,4) && !br_card_image(c.dir,key,&art));
    fail_publish=1;
    assert(!br_card_import(c.dir,buf,n));
    struct stat st;
    assert(!lstat(file,&st) && st.st_size==4 && access("cards/art.part",F_OK));
    fail_publish=0;
    fail_sync=1;
    assert(!br_card_import(c.dir,buf,n) && !lstat(file,&st) && st.st_size==4);
    fail_sync=0;
    char backup[128];
    snprintf(backup,sizeof backup,"cards/art-%016llx.old",(unsigned long long)key);
    assert(!mkdir(backup,0700));
    assert(!br_card_import(c.dir,buf,n) && !lstat(file,&st) && st.st_size==4 && !rmdir(backup));
    assert(br_card_import(c.dir,buf,n)==key && br_card_image(c.dir,key,&art));
    cover_clear(&art);
    assert(!unlink(file) && !mkdir(file,0700));
    assert(!br_card_import(c.dir,buf,n) && !rmdir(file));
    assert(br_card_import(c.dir,buf,n)==key);
    puts("PASS FAT cover repair, failed publication restores the old file, conflicting folder kept");
    BrCard a={.id=2,.cover=key,.alias="日本語 ✨"}, b={.id=1,.alias="Other game"};
    BrCards stale={0};
    assert(br_cards_open(&stale,"cards"));
    assert(br_card_put(&c,&a));
    assert(!br_card_put(&stale,&b) && stale.generation==0);
    br_cards_close(&stale);
    assert(br_cards_open(&stale,"cards") && br_card_get(&stale,2).cover==key);
    assert(br_card_put(&c,&b));
    assert(!br_card_put(&stale,&(BrCard){.id=3,.favorite=1}));
    br_cards_close(&stale);
    assert(c.rows[0].id==1 && c.rows[1].id==2);
    IzLibraryEntry e={.name="new/game.xci",.title_id=2,.title="Original",.art_key=234};
    br_card_apply(&c,&e);
    assert(e.art_key!=234 && !strcmp(e.alias,a.alias) && !strcmp(e.title,"Original"));
    assert(!strcmp(br_card_lookup_title(&e),"Original"));
    assert(!strcmp(br_card_lookup_title(&(IzLibraryEntry){.name="folder/Game",.alias="My choice"}),"Game"));
    br_card_apply(&c,&e);
    br_card_strip(&e);
    assert(e.art_key==234 && !*e.alias && !e.custom_art);
    br_cards_close(&c);
    assert(br_cards_open(&c,"cards") && br_card_get(&c,2).cover==key && c.generation==2);
    fail_sync=1;
    assert(!br_card_put(&c,&(BrCard){.id=1}) && c.count==2 && c.generation==2);
    fail_sync=0;
    assert(!mkdir("cards/catalog.part",0700));
    assert(!br_card_put(&c,&(BrCard){.id=1}) && c.count==2 && c.generation==2);
    assert(!rmdir("cards/catalog.part"));
    // A media error while reading the older file must not replace it.
    assert(!rename("cards/library-1.dat","saved.dat") && !mkdir("cards/library-1.dat",0700));
    assert(!br_card_put(&c,&(BrCard){.id=1}) && c.generation==2);
    assert(!rmdir("cards/library-1.dat") && !rename("saved.dat","cards/library-1.dat"));
    // Damage to the active file must leave the backup available on reopen.
    assert(!truncate("cards/library-0.dat",20));
    assert(!br_card_put(&c,&(BrCard){.id=1}) && c.generation==2);
    br_cards_close(&c);
    assert(br_cards_open(&c,"cards") && c.generation==1 && c.count==1 && c.rows[0].id==2);
    assert(br_card_put(&c,&(BrCard){.id=2}) && !c.count && c.generation==2);
    br_cards_close(&c);
    assert(br_cards_open(&c,"cards") && !c.count);
    assert(!br_card_put(&c,&(BrCard){.id=0}));
    // One source path, independent members. Reopen, search and filter across both platforms.
    a=(BrCard){.id=0x0100000000000001ULL,.alias="Quest",.collection="RPG",.favorite=1};
    b=(BrCard){.id=0x0100000000000002ULL,.collection="RPG"};
    assert(br_card_put(&c,&a) && br_card_put(&c,&b));
    assert(br_card_put(&c,&(BrCard){.id=0x0400000000000003ULL,.collection="Action"}));
    br_cards_close(&c);
    assert(br_cards_open(&c,"cards"));
    const char *names[3];
    assert(br_card_groups(&c,names,3)==2 && !strcmp(names[0],"Action") && !strcmp(names[1],"RPG"));
    IzLibraryEntry list2[3]={{.name="bundle.xci",.title_id=a.id,.switch1=true},
        {.name="bundle.xci",.title_id=b.id,.switch1=true,.switch2_edition=true},
        {.name="other.nup",.title_id=0x0400000000000003ULL,.nup=true}};
    IzLibraryEntry nups[]={
        {.nup=true,.name="one.nup",.title_id=0x0100001000100000ULL},
        {.nup=true,.name="two.nup",.title_id=0x0400001000100000ULL},
        {.nup=true,.name="edition.nup",.title_id=0x0400001000300000ULL,.switch2_edition=true},
        {.nup=true,.name="missing.nup",.incomplete=true}};
    assert(br_card_view(&c,nups,4,&(BrCardView){.type=BR_SWITCH1})==1 && !strcmp(nups[0].name,"one.nup"));
    assert(br_card_view(&c,nups,4,&(BrCardView){.type=BR_SWITCH2})==2);
    for(unsigned j=0;j<4;j++) assert(nups[j].hidden != br_second_generation(nups+j));
    assert(br_card_view(&c,nups,4,&(BrCardView){.type=BR_ALL})==4);
    assert(br_card_view(&c,list2,3,&(BrCardView){.type=BR_FAVORITES})==1);
    assert(br_card_visible(list2,3)==1 && !list2[0].hidden && list2[1].hidden);
    assert(br_card_view(&c,list2,3,&(BrCardView){.type=BR_SWITCH1})==1 && !list2[0].hidden);
    assert(br_card_view(&c,list2,3,&(BrCardView){.type=BR_SWITCH2})==2 && !list2[1].hidden);
    assert(br_card_view(&c,list2,3,&(BrCardView){BR_GROUP,"RPG"})==2 && br_card_visible(list2,3)==2);
    assert(br_card_view(&c,list2,3,&(BrCardView){BR_SEARCH,"ueSt"})==1 && !list2[0].hidden);
    assert(br_card_view(&c,list2,3,&(BrCardView){BR_SEARCH,"0400"})==1 && !list2[2].hidden);
    assert(br_card_view(&c,list2,3,&(BrCardView){BR_SEARCH,"Absent"})==0);
    assert(br_card_view(&c,list2,3,&(BrCardView){.type=BR_ALL})==3 && br_card_visible(list2,3)==3);
    assert(!strcmp(list2[2].name,"other.nup") && !list2[1].favorite);
    puts("PASS favorites, collections, search by title / alias / ID, combined XCI and clear filter");
    br_cards_close(&c);
    assert(!truncate("cards/library-0.dat",0));
    assert(!truncate("cards/library-1.dat",0));
    assert(!br_cards_open(&c,"cards"));
    puts("PASS original title, ambiguous editions, stale edits, media read failure and damage before save");
    puts("PASS exact match, bad codes, UTF-8, decode bounds, stable ID, rollback, failed writes and index isolation");
}
'''
with tempfile.TemporaryDirectory() as d:
    p=Path(d)
    (p/'cards.c').write_text(case)
    Image.new('RGB',(960,540),(66,212,190)).save(p/'art.png')
    subprocess.run(['cc','-g','-O1','-no-pie','-fsanitize=address,undefined','-fno-sanitize-recover=all',
        '-I',src,'-isystem',stb,'cards.c',src/'library_cards.c',src/'cover.c','-lm','-Wl,--wrap=rename','-Wl,--wrap=fsync','-o','test'],cwd=p,check=True)
    subprocess.run(['./test'],cwd=p,check=True)
    subprocess.run(['cc','-std=gnu11','-O1','-g','-no-pie','-Wall','-Werror','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-I',src,repo/'tests/menu_sounds.c','-lm','-o','sounds'],cwd=p,check=True)
    subprocess.run(['./sounds'],cwd=p,check=True,timeout=5)
    subprocess.run(['cc','-std=gnu11','-O1','-g','-no-pie','-Wall','-Werror','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
                    '-I',src,repo/'tests/art_batch.c',src/'library_cards.c','-o','batch'],cwd=p,check=True)
    subprocess.run(['./batch'],cwd=p,check=True)
    subprocess.run(['cc','-std=gnu11','-O1','-g','-no-pie','-Wall','-Werror','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
                    '-I',src,repo/'tests/cover_preferences.c',src/'library_cards.c',src/'settings.c','-Wl,--wrap=write','-Wl,--wrap=rename',
                    '-o','preferences'],cwd=p,check=True)
    subprocess.run(['./preferences'],cwd=p,check=True)
    subprocess.run(['cc','-std=gnu11','-O1','-g','-no-pie','-Wall','-Werror','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-I',src,repo/'tests/release_check.c','-o','release'],cwd=p,check=True)
    subprocess.run(['./release'],cwd=p,check=True)
    browser=(src/'browser.c').read_text()
    def function(signature):
        start=browser.index(signature)
        return browser[start:browser.index('\n}',start)+2]
    (p/'browser_compare.inc').write_text(function('static const char *display_name(')+'\n'+function('static int entry_order('))
    subprocess.run(['cc','-std=gnu11','-O1','-g','-no-pie','-Wall','-Werror','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
                    '-I',src,'-I',p,repo/'tests/library_order.c',src/'library_cards.c','-Wl,--wrap=fsync','-o','order'],
                   cwd=p,check=True)
    subprocess.run(['./order'],cwd=p,check=True,timeout=20)
    subprocess.run(['cc','-std=gnu11','-O1','-g','-no-pie','-Wall','-Werror','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
                    '-I',src,repo/'tests/library_groups.c',src/'library_cards.c',src/'settings.c','-Wl,--wrap=fsync','-o','groups-test'],
                   cwd=p,check=True)
    subprocess.run(['./groups-test'],cwd=p,check=True,timeout=20)
    (p/'grid_sizes.inc').write_text(browser[browser.index('enum { WIDTH ='):browser.index('enum { BRAND_X')])
    # Include the actual cache and worker paths. Re-reading preferences between
    # these two steps would hide loss of the remembered filter on startup.
    startup=browser.index('            card_prefs=br_preferences_load(cards_dir);')
    worker=(src/'library_scan_worker.inc').read_text()
    publish=worker.index('static void apply_library_scan(')
    (p/'startup_view.inc').write_text('\n'.join(function(signature) for signature in (
        'static void apply_card_list(', 'static size_t game_rows(', 'static size_t grid_max(',
        'static void select_entry(', 'static const Entry *find_game(', 'static const Entry *find_member(',
        'static uint32_t library_focus_offset(', 'static void position_library_card(', 'static bool apply_launch_focus(',
        'static void open_archives(', 'static const Entry *archive_entry(', 'static void load_library_cache('))
        +'\n'+worker[publish:worker.index('\n}',publish)+2]
        +'\nstatic Browser open_library(bool error,const char *shortcut_id) {\n'
        +'    const char *cards_dir=br_cards.dir; Browser b={.cache_dir="cache"}; card_view=(BrCardView){0};\n'
        +browser[startup:browser.index('\n        }',startup)]+'\n    load_library_cache(&b); return b;\n}\n')
    subprocess.run(['cc','-std=gnu11','-O1','-g','-no-pie','-Wall','-Werror','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
                    '-I',src,'-I',p,repo/'tests/library_startup.c',src/'library_cards.c',src/'settings.c',
                    src/'library_cache.c',src/'archive_inventory.c',src/'switch_archive.c','-o','startup-test'],cwd=p,check=True)
    subprocess.run(['./startup-test'],cwd=p,check=True,timeout=20)
