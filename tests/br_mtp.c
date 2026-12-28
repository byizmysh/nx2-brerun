// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <unistd.h>
#include <sys/statvfs.h>
static int sd_statvfs(const char *path,struct statvfs *st);
#define statvfs(path,data) sd_statvfs(path,data)
#include "../src/br_mtp.c"
#undef statvfs

static bool missing;
static int sd_statvfs(const char *path,struct statvfs *st) {
    assert(!strcmp(path,"sdmc:/"));
    *st=(struct statvfs){.f_frsize=4096,.f_blocks=8192,.f_bavail=256};
    return missing?-1:0;
}


static atomic_bool stop;
typedef struct {
    uint8_t bytes[2*BULK];
    size_t pos,len,step;
    uint16_t result;
    uint8_t file[2*BULK];
    unsigned zlp;
    uint32_t returned;
    size_t file_size;
    bool disconnect;
    uint8_t dataset[MAX_DATA];
    size_t size;
} Host;
static Host host;

static bool usb(void *ctx,bool send,uint8_t *bytes,size_t cap,size_t *n,bool idle) {
    Host *h=ctx;
    (void)idle;
    if(send) {
        *n=cap;
        if(!cap) { h->zlp++; return true; }
        if(bytes==rx) {
            if(h->disconnect && h->file_size) return false;
            assert(h->file_size+cap<=sizeof h->file);
            memcpy(h->file+h->file_size,bytes,cap);
            h->file_size+=cap;
            return true;
        }
        if(bytes[4]==3 && cap==16) h->returned=get32(bytes+12);
        assert(cap>=12 && cap<=MAX_DATA && get32(bytes)==cap);
        if(bytes[4]==3) h->result=bytes[6]|bytes[7]<<8;
        else {
            assert(bytes[4]==2);
            memcpy(h->dataset,bytes,cap);
            h->size=cap;
        }
        return true;
    }
    if(h->len==h->pos) return false;
    size_t count=h->len-h->pos;
    uint32_t cmd=get32(h->bytes);
    if(h->pos<cmd && cmd-h->pos<count) count=cmd-h->pos;
    if(h->step && count>h->step) count=h->step;
    if(count>cap) count=cap;
    memcpy(bytes,h->bytes+h->pos,count);
    h->pos+=count;
    *n=count;
    return true;
}
static Packet command(uint16_t op,uint32_t xid) {
    host.len=host.pos=host.size=host.result=host.file_size=host.zlp=host.returned=0;
    Packet p={host.bytes,12,sizeof host.bytes,false};
    header(&p,1,op,xid);
    return p;
}
static void arg(Packet *p,uint32_t value) {
    put(p,value,4);
    p->bytes[0]=p->len;
}
static bool run(Inbox *in,Packet *p) {
    assert(!p->bad);
    host.len=p->len;
    return transaction(in);
}
static void note(void *ctx,const char *msg) { (void)ctx; (void)msg; }


static int offered,written;
static uint64_t size_hint;
static BrMtpResult preflight=BR_MTP_OK,publish=BR_MTP_OK;
static bool cancel,short_read;
static BrMtpResult save(void *ctx,const char *name,uint64_t bytes,BrMtpRead read,void *source) {
    (void)ctx;
    assert(name[0]);
    if(!read) {
        offered++;
        size_hint=bytes;
        assert(!source);
        return preflight;
    }
    assert(size_hint==bytes && source);
    if(short_read) return BR_MTP_ERROR;
    uint8_t chunk[113];
    uint64_t have=0;
    while(have<bytes) {
        int n=read(source,chunk,sizeof chunk);
        if(n<=0) return BR_MTP_ERROR;
        assert(n<=(int)sizeof chunk);
        for(int i=0;i<n;i++) assert(chunk[i]==(uint8_t)(have+i));
        have+=n;
        if(cancel) atomic_store(&stop,true);
    }
    assert(have==bytes && !read(source,chunk,sizeof chunk));
    if(publish==BR_MTP_OK) written++;
    return publish;
}

static Packet info(uint32_t xid,const char *name,uint32_t size) {
    Packet p=command(0x100c,xid);
    arg(&p,STORAGE); arg(&p,UINT32_MAX);
    Packet d={p.bytes+p.len,12,p.limit-p.len,false};
    put(&d,STORAGE,4); put(&d,0x3000,2); put(&d,0,2); put(&d,size,4);
    for(unsigned i=12;i<52;i++) put(&d,0,1);
    str16(&d,name); put(&d,0,3);
    header(&d,2,0x100c,xid);
    assert(!d.bad);
    p.len+=d.len;
    return p;
}

static Packet payload(uint32_t xid,size_t count) {
    Packet p=command(0x100d,xid);
    Packet d={p.bytes+p.len,12,p.limit-p.len,false};
    for(size_t i=0;i<count;i++) put(&d,i,1);
    header(&d,2,0x100d,xid);
    assert(!d.bad);
    p.len+=d.len;
    return p;
}

static Packet properties(uint32_t xid,const char *name,uint64_t size) {
    Packet p=command(0x9808,xid);
    arg(&p,STORAGE);arg(&p,UINT32_MAX);arg(&p,0x3000);arg(&p,size>>32);arg(&p,(uint32_t)size);
    Packet d={p.bytes+p.len,12,p.limit-p.len,false};
    put(&d,3,4);
    put(&d,0,4);put(&d,0xdc44,2);put(&d,0xffff,2);str16(&d,"Game");
    put(&d,0,4);put(&d,0xdc07,2);put(&d,0xffff,2);str16(&d,name);
    put(&d,0,4);put(&d,0xdc04,2);put(&d,8,2);put(&d,size,8);
    header(&d,2,0x9808,xid);
    assert(!d.bad);
    p.len+=d.len;
    return p;
}

static void large_objects(void) {
    Receipt objects[4]={0};
    Inbox in={.stop=&stop,.io=usb,.packet_size=512,.bus=&host,.note=note,
        .session=42,.accept=save,.receipts=objects};
    host.step=2;
    Packet p=command(0x1001,1);
    assert(run(&in,&p) && host.result==0x2001);
    unsigned ops=22+1+2*host.dataset[20];
    assert(get16(host.dataset+ops+4+2*(get32(host.dataset+ops)-1))==0x9808);
    p=command(0x9802,2);arg(&p,0xdc07);arg(&p,0x3000);
    assert(run(&in,&p) && host.dataset[16]==1);
    uint64_t size=(UINT64_C(17)<<32)+331;
    p=properties(3,"huge.nsp",size);
    assert(run(&in,&p) && host.result==0x2001 && size_hint==size && in.pending);
    p=payload(4,331); // truncated 32-bit header must never authorize a publish
    assert(!run(&in,&p) && !in.count);
    p=properties(5,"huge.nsp",size);p.bytes[p.len-8]^=1;
    assert(run(&in,&p) && host.result==0x2014 && !in.pending);
    p=properties(6,"../huge.nsp",size);
    assert(run(&in,&p) && host.result==0x2014);
    p=properties(7,"huge.nsp",size);p.bytes[32+12]=4;
    assert(run(&in,&p) && host.result==0x2014);
    p=properties(8,"huge.nsp",UINT64_MAX);
    assert(run(&in,&p) && host.result==0x201d && !in.pending);
    p=properties(9,"small.nsp",177);
    assert(run(&in,&p) && host.result==0x2001);
    p=payload(10,177);
    assert(run(&in,&p) && host.result==0x2001 && in.count==1);
    objects[0].size=size;
    p=command(0x9803,11);arg(&p,1);arg(&p,0xdc04);
    assert(run(&in,&p) && get32(host.dataset+12)==331 && get32(host.dataset+16)==17);
    p=command(0x1008,12);arg(&p,1);
    assert(run(&in,&p) && get32(host.dataset+20)==UINT32_MAX);
    assert(data_length(UINT32_MAX-13)==UINT32_MAX-1 && data_length(UINT32_MAX-12)==UINT32_MAX);
    assert(data_length(UINT64_C(1)<<32)==UINT32_MAX);
    puts("PASS MTP 64-bit object properties, filename negotiation, metadata bounds, 68 GiB size and truncated header");
}

static void uploads(Inbox *in) {
    static Receipt receipts[RECEIPTS];
    in->receipts=receipts;
    in->accept=save;
    host.step=0;
    Packet p=command(0x1002,0); arg(&p,4);
    assert(run(in,&p) && host.result==0x2001);
    p=command(0x1005,1); arg(&p,STORAGE);
    assert(run(in,&p) && host.result==0x2001 && host.dataset[16]==0);
    assert(get32(host.dataset+26)==1024*1024);
    missing=true;
    p=command(0x1005,2); arg(&p,STORAGE);
    assert(run(in,&p) && host.result==0x2013 && !host.size);
    missing=false;
    p=command(0x100d,1);
    assert(run(in,&p) && host.result==0x2015);
    p=info(2,"foo.zip",17);
    assert(run(in,&p) && host.result==0x2001 && offered==1 && in->pending && !written);
    host.step=1;
    p=payload(3,17);
    assert(run(in,&p) && host.result==0x2001 && written==1 && in->count==1);
    p=command(0x1007,4); arg(&p,STORAGE);
    assert(run(in,&p) && host.result==0x2001 && get32(host.dataset+12)==1 && get32(host.dataset+16)==1);
    p=command(0x1008,5); arg(&p,1);
    assert(run(in,&p) && host.result==0x2001 && get32(host.dataset+20)==17 && host.dataset[64]==8);
    p=command(0x1009,6); arg(&p,1);
    assert(run(in,&p) && host.result==0x200f);
    p=command(0x100b,7); arg(&p,1);
    assert(run(in,&p) && host.result==0x200f);
    p=command(0x9803,8); arg(&p,1); arg(&p,0xdc04);
    assert(run(in,&p) && host.result==0x2001 && get32(host.dataset+12)==17);
    p=info(9,"FOO.ZIP",33);
    assert(run(in,&p) && host.result==0x200f && offered==1 && !in->pending);
    p=info(10,"../escape",22);
    assert(run(in,&p) && host.result==0x2014 && offered==1);
    p=info(11,".file",22);
    assert(run(in,&p) && host.result==0x2014 && offered==1);
    p=info(12,"huge.nup",UINT32_MAX);
    assert(run(in,&p) && host.result==0x201d && offered==1);
    p=info(13,"empty.nup",0);
    assert(run(in,&p) && host.result==0x201d && offered==1);
    p=info(14,"a.zip",13);
    p.bytes[20+12+52+2]=0xd8; // unpaired surrogate
    assert(run(in,&p) && host.result==0x2014);
    p=info(15,"a.zip",13);
    p.bytes[20+12+52+1]=0;
    assert(run(in,&p) && host.result==0x2014);
    p=info(16,"a.zip",13);
    p.bytes[20+12+52]=255;
    assert(run(in,&p) && host.result==0x2014);
    p=info(17,"a.zip",13);
    p.bytes[20+12+42]=1; // directory
    assert(run(in,&p) && host.result==0x2014);
    p=info(18,"foo.nup",13);
    p.bytes[20+12+38]=5;
    assert(run(in,&p) && host.result==0x201a);
    p=info(19,"foo.nup",13);
    p.bytes[20+8]=1; // transaction mismatch
    assert(!run(in,&p));
    p=info(20,"foo.nup",13);
    preflight=BR_MTP_FULL;
    assert(run(in,&p) && host.result==0x200c && !in->pending);
    preflight=BR_MTP_OK;
    host.step=0;
    p=info(21,"AA.zip",BULK+609);
    p.bytes[85]=0x3d; p.bytes[86]=0xd8; p.bytes[87]=0; p.bytes[88]=0xde;
    assert(run(in,&p) && host.result==0x2001);
    p=payload(22,BULK+609);
    assert(run(in,&p) && host.result==0x2001 && written==2);
    assert(!strcmp(in->receipts[1].name,"\xf0\x9f\x98\x80.zip"));
    p=info(23,"upload.ips",2000);
    assert(run(in,&p) && host.result==0x2001);
    p=payload(23,2000);
    assert(run(in,&p) && host.result==0x2004 && !in->pending && written==2);
    p=info(24,"upload.ips",2000);
    assert(run(in,&p) && host.result==0x2001);
    p=payload(25,1999); // invalid size
    assert(!run(in,&p) && !in->pending && written==2);
    p=info(26,"upload.ips",2000);
    assert(run(in,&p) && host.result==0x2001);
    p=payload(27,2000); p.len--; // dropped cable
    assert(!run(in,&p) && !in->pending && written==2);
    p=info(28,"upload.ips",2000);
    assert(run(in,&p) && host.result==0x2001);
    p=payload(29,2000);
    short_read=true;
    assert(run(in,&p) && host.pos==host.len && host.result==0x2002 && written==2);
    short_read=false;
    p=info(30,"upload.ips",2000);
    assert(run(in,&p) && host.result==0x2001);
    p=payload(31,2000);
    publish=BR_MTP_ERROR;
    assert(run(in,&p) && host.result==0x2002 && written==2);
    publish=BR_MTP_OK;
    p=info(32,"upload.ips",2000);
    assert(run(in,&p) && host.result==0x2001);
    p=payload(33,2000);
    cancel=true;
    assert(!run(in,&p) && in->count==2);
    atomic_store(&stop,false);
    cancel=false;
    p=info(34,"test.nsp",1024);
    assert(run(in,&p) && host.result==0x2001);
    p=command(0x1003,35);
    assert(run(in,&p) && host.result==0x2001 && !in->session && !in->pending && !in->count);
    p=command(0x1002,0); arg(&p,1);
    assert(run(in,&p) && host.result==0x2001);
    p=command(0x100d,1);
    assert(run(in,&p) && host.result==0x2015);
    p=info(2,"cover.png",700);
    p.bytes[20+12+4]=0x0b; p.bytes[20+12+5]=0x38;
    assert(run(in,&p) && host.result==0x2001);
    p=payload(3,700);
    assert(run(in,&p) && host.result==0x2001 && in->count==1);
    p=command(0x1008,4); arg(&p,1);
    assert(run(in,&p) && get16(host.dataset+16)==0x380b);
    p=command(0x1007,5); arg(&p,STORAGE); arg(&p,0x3000);
    assert(run(in,&p) && !get32(host.dataset+12));
    p=command(0x1007,6); arg(&p,STORAGE); arg(&p,0x380b);
    assert(run(in,&p) && get32(host.dataset+12)==1);
    p=info(7,"bad.zip",100);
    p.bytes[20+12+4]=0x01; p.bytes[20+12+5]=0x38;
    assert(run(in,&p) && host.result==0x2014);
}


static void share_zip(Inbox *in) {
    assert(!in->accept && !in->session);
    Receipt shared={0};
    in->receipts=&shared;
    const uint32_t bytes=BULK+512-12;
    uint8_t *archive=malloc(bytes);
    assert(archive);
    for(unsigned i=0;i<bytes;i++) archive[i]=i;
    memcpy(archive,"PK\003\004",4);
    FILE *f=fopen("fixture","wb");
    assert(f && fwrite(archive,1,bytes,f)==bytes && !fclose(f));
    assert(!prepare_download(in,"fixture","../bad.zip"));
    assert(!prepare_download(in,"fixture","save/save.zip"));
    assert(!prepare_download(in,"fixture","save.nup"));
    assert(!prepare_download(in,"missing","backup.zip"));
    assert(!symlink("fixture","alias") && !prepare_download(in,"alias","backup.zip"));
    assert(prepare_download(in,"fixture","backup.zip"));
    assert(!rename("fixture","old"));
    assert(in->count==1 && shared.size==bytes && !strcmp(shared.name,"backup.zip"));
    Packet p=command(0x1002,0); arg(&p,14);
    assert(run(in,&p) && host.result==0x2001);
    p=command(0x1005,1); arg(&p,STORAGE);
    assert(run(in,&p) && host.result==0x2001 && host.dataset[16]==1 && get32(host.dataset+18)==bytes);
    p=command(0x1007,2); arg(&p,STORAGE);
    assert(run(in,&p) && get32(host.dataset+12)==1 && get32(host.dataset+16)==1);
    p=command(0x1009,3); arg(&p,2);
    assert(run(in,&p) && host.result==0x2009 && !host.file_size);
    p=command(0x100c,4); arg(&p,STORAGE); arg(&p,0);
    assert(run(in,&p) && host.result==0x200e);
    p=command(0x100b,5); arg(&p,1);
    assert(run(in,&p) && host.result==0x200f);
    p=command(0x1009,6); arg(&p,1);
    assert(run(in,&p) && host.result==0x2001 && host.file_size==bytes+12 && host.zlp==1);
    assert(get32(host.file)==bytes+12 && !memcmp(host.file+12,archive,bytes));
    p=command(0x101b,7); arg(&p,1); arg(&p,bytes-7); arg(&p,UINT32_MAX);
    assert(run(in,&p) && host.result==0x2001 && host.file_size==19 && !host.zlp);
    assert(!memcmp(host.file+12,archive+bytes-7,7) && host.returned==7);
    p=command(0x101b,8); arg(&p,1); arg(&p,bytes+1); arg(&p,UINT32_MAX);
    assert(run(in,&p) && host.result==0x201d && !host.file_size);
    p=command(0x1003,9); assert(run(in,&p) && !in->session && in->count==1);
    p=command(0x1002,0); arg(&p,15);
    assert(run(in,&p) && in->session==15);
    host.disconnect=true;
    p=command(0x1009,1); arg(&p,1);
    assert(!run(in,&p) && host.file_size==BULK && !host.result);
    host.disconnect=false;
    assert(!truncate("old",23));
    p=command(0x1009,2); arg(&p,1);
    assert(!run(in,&p) && !host.result);
    assert(!fclose(in->download));
    in->download=NULL;
    in->session=in->count=0;
    in->receipts=NULL;
    free(archive);
    puts("PASS one read-only backup, pinned handle, full and range requests, USB termination and disconnect");
}

int main(void) {
    Inbox in={.stop=&stop,.packet_size=512,.io=usb,.bus=&host,.note=note};
    host.step=1;
    Packet p=command(0x1001,0);
    assert(run(&in,&p) && host.result==0x2001 && host.size>80);
    p=command(0x1004,1);
    assert(run(&in,&p) && host.result==0x2003);
    p=command(0x1002,0); arg(&p,79);
    assert(run(&in,&p) && host.result==0x2001 && in.session==79);
    p=command(0x1007,1); arg(&p,STORAGE); arg(&p,0); arg(&p,UINT32_MAX);
    assert(run(&in,&p) && host.result==0x2001 && !get32(host.dataset+12));
    host.step=0;
    p=command(0x1005,2); arg(&p,STORAGE);
    assert(run(&in,&p) && host.result==0x2001 && host.dataset[16]==1);
    p=command(0x1010,3); // unsupported
    assert(run(&in,&p) && host.result==0x2005);
    p=command(0x1003,4);
    assert(run(&in,&p) && !in.session);
    p=command(0x1001,0); p.bytes[0]=33;
    assert(!run(&in,&p));
    p=command(0x1001,0); p.bytes[0]=4;
    assert(!run(&in,&p));
    p=command(0x1001,0); p.bytes[4]=2;
    assert(!run(&in,&p));
    p=command(0x1001,0); atomic_store(&stop,true);
    assert(!run(&in,&p));
    atomic_store(&stop,false);
    share_zip(&in);
    uploads(&in);
    large_objects();
    puts("PASS USB MTP");
}
