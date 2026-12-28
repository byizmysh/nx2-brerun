// SPDX-License-Identifier: GPL-2.0-only
#include "br_mtp.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <sys/statvfs.h>
#include <sys/stat.h>
#include <sys/types.h>

#define PRODUCT "NX2 BreRun"
#define SERIAL "BRERUNMTP001"
#define SHARE_SERIAL "BRERUNSAVE01"
enum { STORAGE=0x10001, BULK=256*1024, MAX_CMD=32, MAX_DATA=4096, MAX_REPLY=32, RECEIPTS=64 };

typedef struct {
    uint64_t size;
    uint16_t format;
    char name[201];
    uint8_t wire[511];
} Receipt;

typedef struct {
    void *ctx;
    const atomic_bool *stop;
    BrMtpAccept accept;
    BrMtpNote note;
    char label[64];
    uint32_t session, last_write;
    bool pending, have_write;
    Receipt *receipts;
    FILE *download;
    unsigned count;
    size_t packet_size;
    // An I/O call owns its DMA page until the matching USB report arrives.
    bool (*io)(void *,bool,uint8_t *,size_t,size_t *,bool);
    void *bus;
} Inbox;

static _Alignas(4096) uint8_t rx[BULK], tx[MAX_DATA];

static bool stopped(const Inbox *in) { return atomic_load(in->stop); }

static bool receive_block(Inbox *in,size_t expected,size_t *got,bool idle) {
    size_t packet=in->packet_size, want=expected>BULK?BULK:(expected+packet-1)/packet*packet;
    // Hosts may send a terminating zero-length packet after a full USB packet.
    for(unsigned retry=0;retry<4 && !stopped(in);retry++) {
        if(!in->io(in->bus,false,rx,want,got,idle) || *got>want) return false;
        if(*got) return true;
    }
    return false;
}

static bool send_block(Inbox *in,const uint8_t *bytes,size_t size) {
    size_t got=0;
    if(size>sizeof tx || stopped(in)) return false;
    if(bytes!=tx) memcpy(tx,bytes,size);
    if(!in->io(in->bus,true,tx,size,&got,false) || got!=size) return false;
    return size%in->packet_size || (in->io(in->bus,true,tx,0,&got,false) && !got);
}

typedef struct { uint8_t *bytes; size_t len, limit; bool bad; } Packet;
static uint32_t get32(const uint8_t *s) {
    return s[0] | (uint32_t)s[1]<<8 | (uint32_t)s[2]<<16 | (uint32_t)s[3]<<24;
}
static void put(Packet *p, uint64_t value, unsigned size) {
    if (size > p->limit-p->len) { p->bad=true; return; }
    for (unsigned i=0;i<size;i++) { p->bytes[p->len++]=(uint8_t)value; value>>=8; }
}
static void str16(Packet *p,const char *s) {
    size_t n=strlen(s);
    if (n>254) { p->bad=true; return; }
    put(p,n ? n+1 : 0,1);
    if (n) for (size_t i=0;i<=n;i++) put(p,(uint8_t)s[i],2);
}
static void header(Packet *p,uint16_t type,uint16_t code,uint32_t xid) {
    Packet h={p->bytes,0,12,false};
    put(&h,p->len,4); put(&h,type,2); put(&h,code,2); put(&h,xid,4);
}
static void device_info(Packet *p,bool writable,bool share) {
    const uint16_t ops[]={0x1001,0x1002,0x1003,0x1004,0x1005,0x1006,0x1007,0x1008,0x1014,0x1015,0x9801,0x9802,0x9803,0x100c,0x100d,0x9808};
    put(p,100,2); put(p,6,4); put(p,100,2); str16(p,"microsoft.com: 1.0;"); put(p,0,2);
    size_t count=sizeof ops/sizeof *ops-(writable?0:3);
    put(p,count+(share?2:0),4);
    for(size_t i=0;i<count;i++) put(p,ops[i],2);
    if(share) { put(p,0x1009,2); put(p,0x101b,2); }
    put(p,0,4); // No events.
    put(p,1,4); put(p,0xd402,2); // DeviceFriendlyName, read-only.
    put(p,0,4); // No capture formats.
    // Some hosts describe artwork as an image rather than a generic file.
    put(p,4,4); put(p,0x3000,2); put(p,0x3801,2); put(p,0x3808,2); put(p,0x380b,2);
    str16(p,"IZMYSH"); str16(p,PRODUCT); str16(p,"1.0"); str16(p,share?SHARE_SERIAL:SERIAL);
}

// A non-streaming container can span multiple short USB transfers. Bound it
// before copying and never treat a trailing fragment as the next command.
static size_t container(Inbox *in,uint8_t *dest,size_t limit,bool idle) {
    size_t pos=0,need=limit;
    do {
        size_t n=0;
        if(!receive_block(in,pos<4?in->packet_size:need-pos,&n,!pos && idle) || n>need-pos) return 0;
        memcpy(dest+pos,rx,n);
        if(pos<4 && pos+n>=4) {
            need=get32(dest);
            if(need<12 || need>limit || pos+n>need) return 0;
        }
        pos+=n;
    } while(pos<need);
    return pos;
}

#include "br_mtp_upload.inc"
#include "br_mtp_download.inc"

static bool transaction(Inbox *in) {
    uint8_t cmd[MAX_CMD],reply[MAX_REPLY];
    size_t n=container(in,cmd,sizeof cmd,true);
    if(!n || n%4 || cmd[4]!=1 || cmd[5]) return false;
    const uint16_t op=cmd[6]|cmd[7]<<8;
    uint16_t rc=0x2001;
    uint32_t xid=get32(cmd+8), arg=n>=16?get32(cmd+12):0;
    Packet d={tx,12,MAX_DATA,false}, r={reply,12,MAX_REPLY,false};
    if(!in->session && op!=0x1001 && op!=0x1002) rc=0x2003;
    else switch(op) {
        case 0x1001: device_info(&d,in->accept!=NULL,in->download!=NULL); break;
        case 0x1002:
            if(!arg || n!=16) rc=0x201d;
            else if(in->session) { rc=0x201e; put(&r,in->session,4); }
            else { in->session=arg; in->note(in->ctx,"MTP connected."); }
            break;
        case 0x1003:
            in->session=0;
            in->pending=in->have_write=false;
            if(!in->download) in->count=0;
            break;
        case 0x1004: put(&d,1,4); put(&d,STORAGE,4); break;
        case 0x1005:
            if(arg!=STORAGE) { rc=0x2008; break; }
            if(!storage(in,&d)) rc=0x2013;
            break;
        case 0x1006: case 0x1007:
            if(n<16) rc=0x201d;
            else if(arg!=STORAGE && arg!=UINT32_MAX && arg!=0) rc=0x2008;
            else if(n>=24 && get32(cmd+20)!=0 && get32(cmd+20)!=UINT32_MAX) rc=0x2009;
            else {
                uint32_t kind=n>=20?get32(cmd+16):0;
                unsigned matches=0;
                for(unsigned i=0;i<in->count;i++)
                    if(!kind || kind==UINT32_MAX || kind==in->receipts[i].format) matches++;
                put(op==0x1006?&r:&d,matches,4);
                if(op==0x1007) for(unsigned i=0;i<in->count;i++)
                    if(!kind || kind==UINT32_MAX || kind==in->receipts[i].format) put(&d,i+1,4);
            }
            break;
        case 0x1008:
            if(arg && arg<=in->count) object_info(&d,in->receipts+arg-1);
            else rc=0x2009;
            break;
        case 0x100b: rc=0x200f; break; // Never delete files.
        case 0x1009: case 0x101b: {
            if(!in->download) { rc=0x200f; break; }
            if(arg!=1) { rc=0x2009; break; }
            if(n!=(op==0x1009?16u:24u)) { rc=0x201d; break; }
            uint32_t start=op==0x1009?0:get32(cmd+16);
            if(start>in->receipts->size) { rc=0x201d; break; }
            uint64_t amount=in->receipts->size-start;
            if(op==0x101b && amount>get32(cmd+20)) amount=get32(cmd+20);
            if(!send_download(in,op,xid,start,amount)) return false;
            if(op==0x101b) put(&r,amount,4);
            break;
        }
        case 0x100c: case 0x9808: case 0x100d:
            if(!in->accept) { rc=0x200e; break; }
            if(in->have_write && (int32_t)(xid-in->last_write)<=0) {
                in->pending=false;
                rc=0x2004;
                break;
            }
            in->last_write=xid;
            in->have_write=true;
            if(op!=0x100d) {
                in->pending=false;
                if(n!=(op==0x9808?32u:20u)) rc=0x201d;
                else rc=offer(in,op,xid,cmd,&r);
            } else if(n!=12) { in->pending=false; rc=0x201d; }
            else rc=upload(in,xid);
            if(!rc) return false;
            break;
        case 0x1014: case 0x1015:
            if(arg!=0xd402) { rc=0x200a; break; }
            if(op==0x1014) { put(&d,arg,2); put(&d,0xffff,2); put(&d,0,1); str16(&d,PRODUCT); }
            str16(&d,PRODUCT);
            if(op==0x1014) put(&d,0,1);
            break;
        case 0x9801:
            put(&d,sizeof props/sizeof *props,4);
            for(size_t i=0;i<sizeof props/sizeof *props;i++) put(&d,props[i].code,2);
            break;
        case 0x9802: rc=object_property(in,&d,arg,0,true); break;
        case 0x9803: rc=n<20?0x201d:object_property(in,&d,get32(cmd+16),arg,false); break;
        default: rc=0x2005; break;
    }
    if(d.bad || r.bad) return false;
    if(rc==0x2001 && d.len>12) {
        header(&d,2,op,xid);
        if(!send_block(in,tx,d.len)) return false;
    }
    header(&r,3,rc,xid);
    if(!send_block(in,reply,r.len)) return false;
    if(rc==0x2001 && (op==0x1009 || op==0x101b))
        in->note(in->ctx,op==0x1009 ? "Backup sent. Press B to close USB." :
                 "Backup data sent. Finish copying before closing USB.");
    return true;
}

#ifdef __SWITCH__
#include "br_mtp_usb.inc"
#endif
