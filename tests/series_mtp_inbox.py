"""Production USB accept callback with fragmented reads, cancellations and real file publication."""
from pathlib import Path
import subprocess, tempfile
repo=Path(__file__).resolve().parents[1]
fixture=(repo/'tests/series_transfer_xci.py').read_text().split("source = r'''")[1].split("int main(void) {")[0]
code="#define BR_MTP_TEST 1\n"+fixture+r"""
typedef struct { const uint8_t *p; size_t remaining; } Chunk;
static int fragmented(void *source,void *buf,size_t n) {
    Chunk *c=source;
    if (!c->remaining) return -1;
    if (n>17) n=17;
    if (n>c->remaining) n=c->remaining;
    memcpy(buf,c->p,n); c->remaining-=n; c->p+=n;
    return (int)n;
}
static int stop_on_read(void *source,void *buf,size_t n) {
    IzTransfer *t=source;
    memset(buf,0,n);
    atomic_store(&t->stop,true);
    return (int)n;
}
static bool accept_test(void *ctx,const char *path,char *why,size_t room) {
    (void)why;(void)room;
    IzTransfer *t=ctx;
    assert(t && t->queue_draft.count==1 && t->queue_draft.items[0].state==IZ_QUEUE_INSTALLING);
    struct stat s;
    return strstr(path,".usb-") && !stat(path,&s) && s.st_size==15;
}
int main(void) {
    IzTransfer t={0}; uint8_t data[0x300];sample(data);
    assert(br_transfer_usb_open(&t,BR_RX_GAMES,"games",0,42));
    assert(usb_accept(&t,"../bad.nsp",100,NULL,NULL)==BR_MTP_INVALID);
    assert(usb_accept(&t,"a.zip",100,NULL,NULL)==BR_MTP_INVALID);
    assert(usb_allowed(&t,"game.xci",UINT64_C(1)<<32));
    assert(usb_allowed(&t,"game.nsp",UINT64_C(1)<<40));
    assert(!usb_allowed(&t,"game.xci",UINT64_MAX));
    assert(usb_accept(&t,"game.xci",INT64_MAX,NULL,NULL)==BR_MTP_FULL);
    assert(usb_accept(&t,"game.xci",sizeof data,NULL,NULL)==BR_MTP_OK);
    Chunk c={data,0x201};
    assert(usb_accept(&t,"game.xci",sizeof data,fragmented,&c)!=BR_MTP_OK);
    assert(access("games/game.xci",F_OK) && !atomic_load(&t.completed));
    c=(Chunk){data,sizeof data};
    assert(usb_accept(&t,"game.xci",sizeof data,fragmented,&c)==BR_MTP_OK);
    assert(!c.remaining && atomic_load(&t.completed)==1);
    FILE *f=fopen("games/game.xci","rb"); uint8_t copy[sizeof data];
    assert(f && fread(copy,1,sizeof data,f)==sizeof data && !fclose(f) && !memcmp(copy,data,sizeof data));
    assert(usb_accept(&t,"GAME.XCI",sizeof data,NULL,NULL)==BR_MTP_EXISTS);
    assert(br_transfer_usb_open(&t,BR_RX_IPS,"temp",0,44));
    t.accept_file=accept_test; t.install_context=&t;
    assert(usb_accept(&t,"../0011.ips",15,NULL,NULL)==BR_MTP_INVALID);
    assert(usb_accept(&t,"0000.ips",15,NULL,NULL)==BR_MTP_INVALID);
    assert(usb_accept(&t,"0011.ips",15,NULL,NULL)==BR_MTP_OK);
    c=(Chunk){data,15};
    assert(usb_accept(&t,"0011.ips",15,fragmented,&c)==BR_MTP_OK);
    assert(usb_accept(&t,"a.pchtxt",524289,NULL,NULL)==BR_MTP_INVALID);
    assert(br_transfer_usb_open(&t,BR_RX_SAVE,"temp",0,46)); t.accept_file=accept_test; t.install_context=&t;
    assert(usb_accept(&t,"backup.zip",15,NULL,NULL)==BR_MTP_OK);
    assert(usb_accept(&t,"a.ips",15,NULL,NULL)==BR_MTP_INVALID);
    c=(Chunk){data,10}; assert(usb_accept(&t,"backup.zip",15,fragmented,&c)!=BR_MTP_OK);
    assert(atomic_load(&t.status)==IZ_TRANSFER_CANCELLED && !atomic_load(&t.completed));
    c=(Chunk){data,15}; assert(usb_accept(&t,"backup.zip",15,fragmented,&c)==BR_MTP_OK);
    assert(atomic_load(&t.status)==IZ_TRANSFER_DONE && atomic_load(&t.completed)==1);
    assert(br_transfer_usb_open(&t,BR_RX_ART,"temp",0,48)); t.accept_file=accept_test; t.install_context=&t;
    assert(usb_accept(&t,"cover.png",1048576,NULL,NULL)==BR_MTP_OK);
    assert(usb_accept(&t,"cover.png",1048577,NULL,NULL)==BR_MTP_INVALID);
    assert(usb_accept(&t,"cover.png",15,stop_on_read,&t)!=BR_MTP_OK);
    assert(atomic_load(&t.status)==IZ_TRANSFER_CANCELLED && !atomic_load(&t.completed));
    assert(t.queue_draft.count==1 && t.queue_draft.items[0].state==IZ_QUEUE_CANCELLED);
    assert(!rmdir("temp"));
    assert(!mkdir("mod",0700) && br_transfer_usb_open(&t,BR_RX_MODS,"mod/downloads",0,50));
    assert(usb_accept(&t,"pack.zip",256,NULL,NULL)==BR_MTP_OK);
    assert(usb_accept(&t,"pack.7z",256,NULL,NULL)==BR_MTP_OK);
    assert(usb_accept(&t,"game.nup",256,NULL,NULL)==BR_MTP_INVALID);
    atomic_store(&t.stop,true);
    assert(usb_accept(&t,"pack.zip",256,NULL,NULL)!=BR_MTP_OK);
    puts("PASS all five MTP inboxes, short reads, collision, failure, retry, cleanup and byte comparison");
}
"""
with tempfile.TemporaryDirectory() as d:
    out=Path(d)
    (out/'test.c').write_text(code)
    subprocess.run(['cc','-std=c11','-D_GNU_SOURCE','-O1','-g','-ffunction-sections','-fdata-sections','-Isrc','-fsanitize=address,undefined','-fno-sanitize-recover=all','-no-pie','-Wl,--gc-sections',str(out/'test.c'),'src/switch_archive.c','src/nup_parts.c','src/nup.c','src/nup_lz4b.c','-lzstd','-lz','-o',str(out/'test')],cwd=repo,check=True)
    subprocess.run([str(out/'test')],cwd=out,check=True)
    assert [p.name for p in (out/'games').iterdir()]==['game.xci']
