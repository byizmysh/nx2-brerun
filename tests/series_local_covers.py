"""Exercise the actual local art worker on an isolated SD tree, forbidding curl initialization."""
from pathlib import Path
import os
import subprocess
import tempfile
from PIL import Image

root=Path(__file__).resolve().parents[1]
stb=os.environ.get('IZ2S_STB_INCLUDE',root.parents[2]/'modules/kaihen-sd-loader/vendor/seedswap/seedswap/source/vendor')
program=r'''
#include "art_download.h"
#include "art_inbox.h"
#include "folder_art.h"
#include <sys/stat.h>
#include <assert.h>
#include <curl/curl.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
CURLcode __wrap_curl_global_init(long flags) { abort(); }
typedef uint64_t u64;
typedef IzLibraryEntry Entry;
typedef struct { unsigned selected,count; Entry *items; } Browser;
enum { CARD_MAIN=0, CARD_LOCAL=7, CARD_LIST_ROWS=9, HidNpadButton_A=1, HidNpadButton_B=2,
       HidNpadButton_L=4, HidNpadButton_R=8, HidNpadButton_Y=64, grid_up=16, grid_down=32 };
static struct { BrArtPicker picker; unsigned row,page; const char *status; } card_tools;
static BrArtRequest request;
static void run(unsigned action,const char *subdir,unsigned row,bool cancel) {
    request=(BrArtRequest){.id=0x1234,.dir="cards",.picker=&card_tools.picker,.local=action,.selected=row};
    strcpy(request.subdir,subdir);
    atomic_init(&request.cancel,cancel);
    atomic_init(&request.finished,false);
    br_art_download(&request);
    assert(atomic_load(&request.finished));
}
static void card_request(Browser *b,const Entry *e,int operation,const char *subdir) {
    assert(e==b->items && e->title_id==0x1234);
    run(operation,subdir ? subdir : "",card_tools.row,false);
}
// ACTUAL_LOCAL_INPUT
#define picker card_tools.picker
static unsigned imported(void) {
    DIR *d=opendir("cards");
    assert(d);
    unsigned count=0;
    struct dirent *e;
    while ((e=readdir(d))) if (!strncmp(e->d_name,"art-",4)) ++count;
    assert(!closedir(d));
    return count;
}
int main(void) {
    run(BR_LOCAL_SCAN,"",0,false);
    assert(picker.count==4 && picker.title==0x1234 && picker.files[0].match);
    assert(!strcmp(picker.files[0].name,"0000000000001234.jpg"));
    assert(picker.files[1].folder && !strcmp(picker.files[1].name,"Album"));
    assert(!strcmp(picker.files[3].name,"bad.PNG"));
    run(BR_LOCAL_APPLY,"",0,false);
    assert(!request.result && !imported());
    run(BR_LOCAL_PREVIEW,"",3,false);
    assert(!picker.data && !picker.preview.pixels && !imported());
    Entry game={.title_id=0x1234};
    Browser b={.items=&game,.count=1};
    card_pick_input(&b,HidNpadButton_A);
    assert(picker.preview.pixels && picker.data && !imported());
    card_pick_input(&b,HidNpadButton_B);
    assert(!picker.preview.pixels && !picker.data && !imported());
    card_pick_input(&b,grid_down);
    assert(card_tools.row==1);
    card_pick_input(&b,HidNpadButton_A);
    assert(!strcmp(picker.subdir,"Album") && !imported());
    card_tools.row=0;
    card_pick_input(&b,HidNpadButton_B);
    assert(!*picker.subdir && picker.count==4);
    br_art_clear(&picker);
    run(BR_LOCAL_SCAN,"../outside",0,false);
    assert(!picker.files);
    run(BR_LOCAL_SCAN,"alias",0,false);
    assert(!picker.files);
    run(BR_LOCAL_SCAN,"Album",0,false);
    assert(picker.count==1 && !strcmp(picker.files[0].name,"Art Ω.JPEG"));
    run(BR_LOCAL_PREVIEW,"",0,true);
    assert(!picker.data && !imported());
    run(BR_LOCAL_PREVIEW,"",0,false);
    assert(picker.preview.pixels && picker.preview.width==64 && !imported());
    assert(!rename("cards/Album/Art Ω.JPEG","old"));
    assert(!symlink("../../old","cards/Album/Art Ω.JPEG"));
    run(BR_LOCAL_APPLY,"",0,false);
    assert(!request.result && !imported());
    assert(!unlink("cards/Album/Art Ω.JPEG"));
    assert(!rename("cards/another.png","cards/Album/Art Ω.JPEG"));
    run(BR_LOCAL_APPLY,"",0,false);
    assert(!request.result && !imported());
    assert(!rename("old","cards/Album/Art Ω.JPEG"));
    card_pick_input(&b,HidNpadButton_A);
    assert(request.result && imported()==1);
    Cover image={0};
    assert(br_card_image("cards",request.result,&image) && image.width==64 && image.height==96);
    cover_clear(&image);
    br_art_clear(&picker);
    assert(!rename("wide.png","cards/Album/Wide.png"));
    run(BR_LOCAL_SCAN,"Album",0,false);
    assert(picker.count==2 && !strcmp(picker.files[1].name,"Wide.png"));
    card_tools.row=1;
    card_pick_input(&b,HidNpadButton_A);
    assert(picker.wide && picker.data && !br_focus_read("cards",0x1234,&image));
    run(BR_LOCAL_BACKGROUND,"",1,true);
    assert(!request.result && !br_focus_read("cards",0x1234,&image));
    card_pick_input(&b,HidNpadButton_Y);
    assert(request.result && br_focus_read("cards",0x1234,&image) && imported()==1);
    assert(image.width==1280 && image.height==720);
    cover_clear(&image);
    br_art_clear(&picker);
    assert(!mkdir("sdmc:",0700));
    const char *self="sdmc:/switch/nx2-brerun/nx2-brerun.nro";
    assert(!br_art_inbox_import(self,"cards/Album/Wide.png","Wide.png"));
    assert(br_art_inbox_import(self,"cards/Album/Wide.png","Wide.png"));
    assert(br_art_inbox_import(self,"cards/Album/Wide.png","../evil.jpg"));
    assert(br_art_inbox_import(self,"cards/bad.PNG","broken.jpg"));
    assert(br_art_inbox_import(self,"cards/huge.png","huge.png"));
    assert(!access("cards/Album/Wide.png",F_OK));
    assert(!rename("cards","actual") && !symlink("actual","cards"));
    run(BR_LOCAL_SCAN,"",0,false);
    assert(!picker.files);
    puts("PASS Title ID, nested Unicode paths, invalid image, no network, preview, explicit save, changed file and symlinks");
}
'''
with tempfile.TemporaryDirectory(prefix='brerun-local-art-') as name:
    work=Path(name)
    cards=work/'cards'
    album=cards/'Album'
    album.mkdir(parents=True)
    (cards/'alias').symlink_to('Album')
    (cards/'symlink.jpg').symlink_to('0000000000001234.jpg')
    (cards/'huge.png').write_bytes(b'0'*(1024*1024+1))
    (cards/'bad.PNG').write_bytes(b'not an image')
    (cards/'empty.jpg').touch()
    Image.new('RGB',(10,10),'red').save(cards/'0000000000001234.jpg')
    Image.new('RGB',(64,96),'blue').save(album/'Art Ω.JPEG')
    Image.new('RGBA',(72,72),'green').save(cards/'another.png')
    Image.new('RGB',(1280,720),'blue').save(work/'wide.png')
    code=(root/'src/library_card_input.inc').read_text()
    controls=code[code.index('static void card_discard_preview('):code.index('static bool card_input(')]
    (work/'local.c').write_text(program.replace('// ACTUAL_LOCAL_INPUT',controls))
    subprocess.run(['cc','-std=gnu11','-Wall','-Werror','-O1','-g','-no-pie','-fsanitize=address,undefined',
        '-fno-sanitize-recover=all','-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
        '-Wl,--wrap=curl_global_init','-Isrc','-isystem',stb,work/'local.c','src/art_download.c',
        'src/library_cards.c','src/cover.c','src/settings.c','src/folder_art.c','-lm','-lcurl','-o',work/'local'],cwd=root,check=True)
    subprocess.run([work/'local'],cwd=work,check=True,timeout=15)
