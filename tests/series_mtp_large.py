"""Exercise the MTP wire parser and real SD writer together. Opt in to a 4 GiB disk test."""
from pathlib import Path
import os, subprocess, tempfile, shutil
repo=Path(__file__).resolve().parents[1]
fixture=(repo/'tests/series_transfer_xci.py').read_text().split("source = r'''")[1].split("int main(void) {")[0]
source=r"""
#define BR_MTP_TEST 1
#include <unistd.h>
#include <errno.h>
#include <stdint.h>
static int fat_reserve(int fd,off_t size) {
    if(size>UINT32_MAX) { errno=EFBIG; return -1; }
    return ftruncate(fd,size);
}
#define ftruncate fat_reserve
#undef _POSIX_C_SOURCE
#undef _DEFAULT_SOURCE
"""+fixture+r"""
#undef ftruncate
#define stopped usb_stopped
#include "br_mtp.c"
#undef stopped
static uint64_t total, sent, cut;
static uint8_t head[0x300],wire[128];
static bool command_sent;
static uint16_t result;
static uint32_t sequence;
static bool bus(void *b,bool send,uint8_t *bytes,size_t cap,size_t *got,bool idle) {
    (void)b;(void)idle;
    if(send) { *got=cap; if(cap) result=get16(bytes+6); return true; }
    if(!command_sent) {
        assert(cap>=12); Packet p={bytes,12,cap,false};header(&p,1,0x100d,sequence);
        *got=12; command_sent=true; return true;
    }
    if(sent==cut+12) return false;
    if(cap>cut+12-sent) cap=(size_t)(cut+12-sent);
    *got=cap;
    size_t pos=0;
    if(!sent) {
        Packet p={bytes,data_length(total),data_length(total),false};
        header(&p,2,0x100d,sequence);
        pos=12;
    }
    uint64_t at=sent+pos-12;
    while(pos<cap) {
        size_t n=4096-at%4096;
        if(n>cap-pos) n=cap-pos;
        memset(bytes+pos,(uint8_t)((at>>12)^(at>>32)),n);
        if(at<sizeof head) memcpy(bytes+pos,head+at,n<sizeof head-at?n:sizeof head-at);
        at+=n;pos+=n;
    }
    sent+=cap;
    return true;
}
static void exercise(bool large) {
    IzTransfer transfer={0};
    assert(br_transfer_usb_open(&transfer,BR_RX_GAMES,"games",large?0:1,45));
    Receipt receipts[2]={0};
    Inbox in={.ctx=&transfer,.session=1,.io=bus,.packet_size=512,.note=usb_note,
        .receipts=receipts,.accept=usb_accept,.stop=&transfer.stop};
    total=(large?(UINT64_C(1)<<32):2*1024*1024)+971;
    sample(head);
    for(int i=0;i<2;i++) {
        cut=i?total:total-501;
        sent=result=0; command_sent=false; sequence++;
        assert(usb_accept(&transfer,"test.xci",total,NULL,NULL)==BR_MTP_OK);
        receipts[0].size=total; strcpy(receipts[0].name,"test.xci"); in.pending=true;
        if(!i) {
            assert(!transaction(&in) && !in.count && !result);
            assert(access("games/test.xci",F_OK) && !atomic_load(&transfer.completed));
            printf("PASS disconnect after %" PRIu64 " bytes without publication\n",cut);
        } else {
            assert(transaction(&in) && in.count==1 && result==0x2001);
            assert(iz_transfer_totals(&transfer).bytes==total && atomic_load(&transfer.received)==total);
        }
    }
    uint64_t step=large?4000ULL*1024*1024:1024*1024;
    unsigned char data[4096];uint64_t offset=0;
    for(unsigned part=1;offset<total;part++) {
        char path[128]; snprintf(path,sizeof path,"games/test.xci/test.xci.%03u",part);
        FILE *f=fopen(path,"rb"); assert(f);
        uint64_t end=offset+step>total?total:offset+step;
        while(offset<end) {
            size_t n=end-offset<sizeof data?end-offset:sizeof data;
            assert(fread(data,1,n,f)==n);
            memset(wire,(uint8_t)((offset>>12)^(offset>>32)),sizeof wire);
            size_t start=offset?0:sizeof head;
            if(!offset) assert(!memcmp(data,head,sizeof head));
            for(size_t i=start;i<n;i+=sizeof wire)
                assert(!memcmp(data+i,wire,n-i<sizeof wire?n-i:sizeof wire));
            offset+=n;
        }
        assert(fgetc(f)==EOF && !ferror(f) && !fclose(f));
    }
    printf("PASS %" PRIu64 " bytes, split publication, byte-for-byte readback\n",offset);
}
int main(void) { exercise(getenv("BR_LARGE_TEST")!=NULL); }
"""
with tempfile.TemporaryDirectory() as d:
    root=Path(d)
    if 'BR_LARGE_TEST' in os.environ and shutil.disk_usage(d).free<6*1024**3:
        raise RuntimeError("Need 6 GiB free for the large transfer test")
    (root/'test.c').write_text(source)
    subprocess.run(['cc','-std=c11','-D_GNU_SOURCE','-O2','-ffunction-sections','-fdata-sections','-Isrc','-fsanitize=address,undefined','-fno-sanitize-recover=all','-no-pie','-Wl,--gc-sections',str(root/'test.c'),'src/switch_archive.c','src/nup_parts.c','src/nup.c','src/nup_lz4b.c','-lzstd','-lz','-o',str(root/'test')],cwd=repo,check=True)
    subprocess.run([str(root/'test')],cwd=root,check=True)
    assert [p.name for p in (root/'games').iterdir()]==['test.xci']
