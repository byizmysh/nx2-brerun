"""Exercise the real hbmenu publisher on a disposable filesystem, with an optional built NRO."""
import os,struct,subprocess,tempfile,zlib
from pathlib import Path
root=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as tmp:
    w=Path(tmp)
    sd=w/'sdmc:/switch'
    app=sd/'nx2-brerun'
    app.mkdir(parents=True)
    program=Path(os.environ['BR_HB_TEMPLATE']).read_bytes() if 'BR_HB_TEMPLATE' in os.environ else b'\0'*16+b'NRO0'+b'\0'*108
    (w/'br-hb.nro').write_bytes(program)
    (w/'nx2-brerun-icon.jpg').write_bytes(b'default icon')
    src=(root/'src/embedded_assets.s').read_text()
    (w/'stub.s').write_text(src[src.index('.section .rodata.br_hb'):]+'.section .note.GNU-stack,"",%progbits\n')
    (w/'check.c').write_text(r'''
#include "hb_shortcuts.h"
#include <stdlib.h>
#include <assert.h>
#include <stdio.h>
#include <unistd.h>
#include <string.h>
#include <sys/stat.h>
static atomic_bool stop;
static unsigned calls;
static bool art(void *ctx,size_t i,Cover *cover) {
    calls++;
    if (i) return false;
    cover->width=5;cover->height=7;cover->pixels=malloc(5*7*4);
    memset(cover->pixels,77,5*7*4);
    return true;
}
void cover_clear(Cover *c) {free(c->pixels);}
static BrHbCard cards[70];
#define GAME "sdmc:/switch/brerun-00000000000000000000000000000000.nro"
#define OTHER "sdmc:/switch/brerun-aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.nro"
#define PRIOR "sdmc:/switch/nx2-brerun/.hb-card.previous"
static BrHbResult sync_cards(size_t n,bool enable,bool prune){
    return br_hb_sync(cards,n,enable,prune,false,art,NULL,&stop);
}
int main(void){
    for(size_t i=0;i<70;i++){
        cards[i].index=i;
        IzShortcut *e=&cards[i].game;
        snprintf(e->title,sizeof e->title,"Fixture %zu",i);
        snprintf(e->id,sizeof e->id,"%032zx",i);
        snprintf(e->title_id,sizeof e->title_id,"%016zx",i+1);
        strcpy(e->revision,e->id);
        e->available=1;e->platform=1;
    }
    FILE *f=fopen(OTHER,"wb");assert(f && fputs("not ours",f)>0 && !fclose(f));
    assert(!br_hb_pending());
    BrHbResult r=sync_cards(70,true,true);
    assert(r.published==70 && calls==70 && !r.errors && br_hb_pending());
    IzShortcut found;
    assert(br_hb_read(cards[0].game.id,&found) && !strcmp(found.title,"Fixture 0"));
    assert(!br_hb_read("../bad",&found));
    r=sync_cards(70,true,true);
    assert(r.unchanged==70 && !r.errors && calls==70);
    assert(!rename(GAME,PRIOR));
    r=sync_cards(70,true,true);
    assert(!r.errors && r.unchanged==70 && access(PRIOR,F_OK)!=0);
    cards[0].art++;
    r=sync_cards(70,true,true);assert(r.published==1 && r.unchanged==69);
    assert(!sync_cards(1,true,false).removed);
    atomic_store(&stop,true);
    assert(!sync_cards(0,false,true).removed && br_hb_pending());
    atomic_store(&stop,false);
    assert(sync_cards(1,true,true).removed==69);
    assert(!link(GAME,"sample.nro"));
    assert(sync_cards(0,false,true).removed==1 && !br_hb_pending());
    assert(!access(OTHER,F_OK) && access(GAME,F_OK)!=0);
    assert(!link(OTHER,GAME));
    assert(sync_cards(1,true,true).errors==1);
    assert(!unlink(GAME));
    assert(sync_cards(1,true,true).published==1);
    // Explicit sync checks even a damaged payload with intact headers.
    f=fopen(GAME,"r+b");
    assert(f && !fseek(f,-300,SEEK_END) && fputc(17,f)==17 && !fclose(f));
    r=br_hb_sync(cards,1,true,true,true,art,NULL,&stop);
    assert(r.errors==1 && !r.unchanged && !r.published);
    assert(!unlink(GAME) && sync_cards(1,true,true).published==1);
    f=fopen(GAME,"r+b");
    assert(f && fputc(99,f)==99 && !fclose(f));
    assert(!br_hb_read(cards[0].game.id,&found));
    r=sync_cards(1,true,true);
    assert(r.errors==1 && !r.unchanged && !r.published);
    assert(sync_cards(0,false,true).removed==0 && !access(GAME,F_OK));
    assert(!unlink(GAME));
    cards[1]=cards[0];r=sync_cards(2,true,true);assert(!r.published && r.skipped>=2);
    return 0;
}
''')
    flags=['cc','-g','-O1','-Wall','-Werror','-no-pie','-fsanitize=address,undefined','-fno-sanitize-recover=all','-I'+str(root/'src')]
    subprocess.run(flags+['check.c','stub.s',root/'src/hb_shortcuts.c',root/'src/shortcut_catalog.c','-lz','-o','check'],check=True,cwd=w)
    subprocess.run([w/'check'],cwd=w,check=True)
    b=(w/'sample.nro').read_bytes()
    assert b[:len(program)]==program and b[16:20]==b'NRO0'
    assert (sd/('brerun-'+'a'*32+'.nro')).read_bytes()==b'not ours'
    a=b[len(program):]
    magic,icon,size,nacp,ns,_,_=struct.unpack_from('<7Q',a)
    assert magic==0x54455341 and icon==56 and nacp==56+size and ns==0x4000
    for i in range(16):assert a[nacp+i*768:][:10]==b'Fixture 0\x00'
    png=a[icon:icon+size]
    assert png[:8]==b'\x89PNG\r\n\x1a\n' and struct.unpack_from('>II',png,16)==(256,256)
    assert zlib.decompress(png[41:-16])==(b'\0'+b'M'*768)*256
    (w/'switch.h').write_text(r'''
#include <assert.h>
#include <stdbool.h>
#define R_FAILED(x) ((x)!=0)
static bool envHasNextLoad(void) {return true;}
static int envSetNextLoad(const char *, const char *);
''')
    (w/'launch.c').write_text(r'''
#define main forward
#include "tools/hbmenu/shortcut.c"
#undef main
static int queued;
static int envSetNextLoad(const char *n,const char *a) {
 assert(!strcmp(n,"sdmc:/switch/nx2-brerun/nx2-brerun.nro"));
 assert(!strcmp(a,BRE_RUN " --brerun-shortcut-v1=hb.00000000000000000000000000000000"));
 ++queued; return 0;
}
int main(void) {
 char *ok[]={"sdmc:/switch/brerun-00000000000000000000000000000000.nro",NULL};
 assert(forward(1,ok) && !queued);
 FILE *f=fopen(BRE_RUN,"wb");assert(f && !fseek(f,127,SEEK_SET) && !fputc(0,f) && !fclose(f));
 assert(!forward(1,ok) && queued==1);
 ok[0]="sdmc:/switch/brerun-invalid.nro";
 assert(forward(1,ok) && queued==1);
}
'''.replace('#define main forward','#include <stdio.h>\n#define main forward'))
    subprocess.run(flags+['-I.','-I'+str(root),'launch.c','-o','launch'],check=True,cwd=w)
    subprocess.run([w/'launch'],check=True,cwd=w)
print('PASS hbmenu: 70 cards, names, PNG, stable sync, rollback, cancellation, conflicts, integrity and handoff')
