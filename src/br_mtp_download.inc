// SPDX-License-Identifier: GPL-2.0-only
// The application creates and verifies one ZIP before enabling the device.
// Hold that file open across all host operations, including partial reads.
// No operation accepts a path, handle lookup outside object 1 or directory.
static bool prepare_download(Inbox *in,const char *path,const char *name) {
    if(in->accept || !path || !name || !in->receipts || in->download) return false;
    size_t len=strlen(name);
    if(len<5 || len>=sizeof in->receipts->name || strcasecmp(name+len-4,".zip")) return false;
    for(size_t i=0;i<len;i++) if((unsigned char)name[i]>126) return false;
    uint8_t utf16[511];
    Packet label={utf16,0,sizeof utf16,false};
    str16(&label,name);
    if(label.bad || !filename(in->receipts,utf16,label.len)) return false;
    struct stat before,opened;
    if(lstat(path,&before) || !S_ISREG(before.st_mode) || before.st_size<22) return false;
    FILE *f=fopen(path,"rb");
    if(!f) return false;
    uint8_t signature[4];
    if(fstat(fileno(f),&opened) || !S_ISREG(opened.st_mode) || opened.st_size!=before.st_size ||
       opened.st_dev!=before.st_dev || opened.st_ino!=before.st_ino ||
       fread(signature,1,sizeof signature,f)!=sizeof signature || memcmp(signature,"PK\003\004",4)) {
        fclose(f);
        return false;
    }
    in->download=f;
    in->count=1;
    in->receipts->format=0x3000;
    in->receipts->size=(uint64_t)opened.st_size;
    strcpy(in->label,"BreRun Backup");
    return true;
}

static bool send_download(Inbox *in,uint16_t op,uint32_t xid,uint64_t start,uint64_t amount) {
    if(!in->download || start>in->receipts->size || amount>in->receipts->size-start ||
       fseeko(in->download,(off_t)start,SEEK_SET)) return false;
    Packet h={rx,data_length(amount),data_length(amount),false};
    header(&h,2,op,xid);
    uint64_t left=amount;
    size_t prefix=12;
    do {
        if(stopped(in)) return false;
        size_t size=left>BULK-prefix?BULK-prefix:left;
        if(size && fread(rx+prefix,1,size,in->download)!=size) return false;
        size_t got=0;
        if(!in->io(in->bus,true,rx,size+prefix,&got,false) || got!=size+prefix) return false;
        left-=size;
        prefix=0;
    } while(left);
    // A single data container spans all blocks. Only its final packet needs
    // zero-length termination if the total is a multiple of the endpoint size.
    size_t got=0;
    return (amount+12u)%in->packet_size || (in->io(in->bus,true,rx,0,&got,false) && !got);
}
