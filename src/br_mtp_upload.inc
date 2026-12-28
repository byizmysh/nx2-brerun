// SPDX-License-Identifier: GPL-2.0-only
// This layer only holds virtual receipts for this MTP session. The caller
// validates each upload and owns staging, cancellation and publication.
static uint16_t get16(const uint8_t *p) { return p[0]|(uint16_t)p[1]<<8; }

static bool filename(Receipt *object,const uint8_t *p,size_t bytes) {
    if(!bytes || *p<2 || 1u+*p*2u>bytes) return false;
    size_t units=*p-1, used=0;
    if(get16(p+1+2*units)) return false;
    for(size_t i=0;i<units;i++) {
        uint32_t ch=get16(p+1+i*2);
        if(ch>=0xd800 && ch<0xdc00) {
            if(++i==units) return false;
            uint32_t low=get16(p+1+i*2);
            if(low<0xdc00 || low>0xdfff) return false;
            ch=0x10000+((ch-0xd800)<<10)+(low-0xdc00);
        }
        if(ch<32 || ch==127 || (ch<128 && strchr("/\\:*?\"<>|",ch)) ||
           (ch>=0xdc00 && ch<=0xdfff)) return false;
        size_t n=ch<128?1:ch<2048?2:ch<65536?3:4;
        if(used+n>=sizeof object->name) return false;
        for(size_t j=n-1;j;j--) {
            object->name[used+j]=(char)(0x80|(ch&63));
            ch>>=6;
        }
        object->name[used]=(char)(ch | (n==1?0:n==2?0xc0:n==3?0xe0:0xf0));
        used+=n;
    }
    object->name[used]=0;
    if(!used || object->name[0]=='.' || object->name[0]==' ' ||
       object->name[used-1]==' ' || object->name[used-1]=='.') return false;
    memcpy(object->wire,p,1+2u*(*p));
    return true;
}

static uint16_t status(Inbox *in,BrMtpResult code) {
    switch(code) {
        case BR_MTP_OK: return 0x2001;
        case BR_MTP_INVALID: in->note(in->ctx,"Unsupported file for this inbox."); return 0x2014;
        case BR_MTP_EXISTS: in->note(in->ctx,"File already exists. Choose another name."); return 0x200f;
        case BR_MTP_FULL: in->note(in->ctx,"Not enough free space."); return 0x200c;
        default: in->note(in->ctx,"Could not save the file."); return 0x2002;
    }
}

// The MTP data header still has a 32-bit length, even for a 64-bit object.
static uint32_t data_length(uint64_t bytes) {
    return bytes>=UINT32_MAX-12u ? UINT32_MAX : (uint32_t)bytes+12;
}

// SendObjectPropList supplies size high word first in the command. The list
// itself uses little-endian values. Only ObjectFileName identifies the file.
static bool file_props(Receipt *item,const uint8_t *p,size_t n,uint32_t store,uint32_t parent) {
    if(n<4) return false;
    uint32_t count=get32(p);
    p+=4; n-=4;
    if(!count || count>64) return false;
    bool named=false;
    for(uint32_t i=0;i<count;i++) {
        if(n<8 || get32(p)) return false;
        uint16_t code=get16(p+4),type=get16(p+6);
        p+=8; n-=8;
        size_t len=0;
        if(type==0xffff && n) len=1+2u*p[0];
        else if(type>=1 && type<=10) len=1u<<((type-1)/2);
        if(!len || len>n) return false;
        if(type==0xffff && len>1 && get16(p+len-2)) return false;
        switch(code) {
            case 0xdc07:
                if(named || type!=0xffff || !filename(item,p,len)) return false;
                named=true;
                break;
            case 0xdc04:
                if(type!=8 || ((uint64_t)get32(p+4)<<32 | get32(p))!=item->size) return false;
                break;
            case 0xdc02: if(type!=4 || get16(p)!=item->format) return false; break;
            case 0xdc01: if(type!=6 || (get32(p)!=store && get32(p)!=STORAGE)) return false; break;
            case 0xdc0b: if(type!=6 || (get32(p)!=parent && get32(p) && get32(p)!=UINT32_MAX)) return false; break;
            default: break; // descriptive metadata is never used as a path
        }
        p+=len; n-=len;
    }
    return named && !n;
}

static uint16_t offer(Inbox *in,uint16_t op,uint32_t xid,const uint8_t *cmd,Packet *reply) {
    size_t n=container(in,tx,sizeof tx,false);
    if(!n || get16(tx+4)!=2 || get16(tx+6)!=op || get32(tx+8)!=xid) return 0;
    uint32_t store=get32(cmd+12),parent=get32(cmd+16);
    if(store && store!=STORAGE && store!=UINT32_MAX) return 0x2008;
    if(parent && parent!=UINT32_MAX) return 0x201a;
    if(in->count>=RECEIPTS) { in->note(in->ctx,"USB session full. Reopen USB to continue."); return 0x200c; }
    Receipt *item=in->receipts+in->count;
    const uint8_t *data=tx+12;
    if(op==0x9808) {
        if(get32(cmd+20)>UINT16_MAX) return 0x2014;
        item->format=get16(cmd+20);
        item->size=(uint64_t)get32(cmd+24)<<32 | get32(cmd+28);
        if(!file_props(item,data,n-12,store,parent)) return status(in,BR_MTP_INVALID);
    } else {
        if(n<12+53) return 0x201d;
        if(get32(data) && get32(data)!=STORAGE) return 0x2008;
        if(get32(data+38) && get32(data+38)!=UINT32_MAX) return 0x201a;
        if(get16(data+42)) return 0x2014;
        item->format=get16(data+4);
        item->size=get32(data+8);
        if(item->size==UINT32_MAX) {
            in->note(in->ctx,"File size missing. Use a 64-bit MTP client or Wi-Fi.");
            return 0x201d;
        }
        if(!filename(item,data+52,n-12-52)) return status(in,BR_MTP_INVALID);
    }
    if(!item->size || item->size>INT64_MAX) return 0x201d;
    const uint16_t format=item->format;
    if(format!=0x3000 && format!=0x3801 && format!=0x3808 && format!=0x380b) return 0x2014;
    if(format!=0x3000) {
        const char *ext=strrchr(item->name,'.');
        bool jpg=ext && (!strcasecmp(ext,".jpg") || !strcasecmp(ext,".jpeg"));
        if(!ext || (format==0x380b ? strcasecmp(ext,".png")!=0 : !jpg)) return status(in,BR_MTP_INVALID);
    }
    for(unsigned i=0;i<in->count;i++)
        if(!strcasecmp(item->name,in->receipts[i].name)) return status(in,BR_MTP_EXISTS);
    BrMtpResult accepted=in->accept(in->ctx,item->name,item->size,NULL,NULL);
    if(accepted!=BR_MTP_OK) return status(in,accepted);
    put(reply,STORAGE,4); put(reply,0,4); put(reply,in->count+1,4);
    in->pending=true;
    return 0x2001;
}

typedef struct {
    Inbox *in;
    uint64_t left;
    size_t pos,end;
    bool failed;
} Input;

static int read_object(void *source,void *buf,size_t capacity) {
    Input *s=source;
    if(s->failed || stopped(s->in)) return -1;
    if(!s->left || !capacity) return 0;
    if(s->pos==s->end) {
        s->pos=0;
        if(!receive_block(s->in,s->left>BULK?BULK:(size_t)s->left,&s->end,false) || s->end>s->left) {
            s->failed=true;
            return -1;
        }
    }
    size_t avail=s->end-s->pos;
    if(avail>capacity) avail=capacity;
    if(buf) memcpy(buf,rx+s->pos,avail);
    s->left-=avail;
    s->pos+=avail;
    return (int)avail;
}

static uint16_t upload(Inbox *in,uint32_t xid) {
    if(!in->pending || in->count>=RECEIPTS) return 0x2015;
    in->pending=false;
    Receipt *item=in->receipts+in->count;
    Input s={.in=in,.left=item->size};
    uint8_t h[12];
    size_t have=0;
    while(have<sizeof h) {
        if(!receive_block(in,sizeof h-have,&s.end,false)) return 0;
        s.pos=s.end>sizeof h-have?sizeof h-have:s.end;
        memcpy(h+have,rx,s.pos);
        have+=s.pos;
    }
    if(get32(h)!=data_length(s.left) || get16(h+4)!=2 || get16(h+6)!=0x100d ||
       get32(h+8)!=xid || s.end-s.pos>s.left) return 0;
    BrMtpResult result=in->accept(in->ctx,item->name,item->size,read_object,&s);
    if(result==BR_MTP_OK && !s.left && !s.failed) {
        in->count++;
        return 0x2001;
    }
    // No byte from a refused file can become a subsequent command.
    if(result==BR_MTP_OK) result=BR_MTP_ERROR;
    // Do not spend minutes draining a multi-GiB object after a failed write.
    // Terminate this session rather than treating more data as a command.
    if(s.left>4*BULK) return 0;
    while(s.left) if(read_object(&s,NULL,BULK)<=0) return 0;
    return status(in,result);
}

static void object_name(Packet *p,const Receipt *obj) {
    for(size_t i=0;i<1u+2u*obj->wire[0];i++) put(p,obj->wire[i],1);
}

static void object_info(Packet *d,const Receipt *obj) {
    put(d,STORAGE,4); put(d,obj->format,2); put(d,1,2); put(d,obj->size>UINT32_MAX?UINT32_MAX:obj->size,4);
    for(unsigned i=12;i<52;i++) put(d,0,1);
    object_name(d,obj);
    put(d,0,3);
}

typedef struct { uint16_t code, type; } Property;
static const Property props[]={
    {0xdc01,6}, {0xdc02,4}, {0xdc03,4}, {0xdc04,8}, {0xdc07,0xffff},
    {0xdc0b,6}, {0xdc41,10}, {0xdc44,0xffff}
};

static uint16_t object_property(Inbox *in,Packet *d,uint32_t code,uint32_t handle,bool desc) {
    for(size_t i=0;i<sizeof props/sizeof *props;i++) if(code==props[i].code) {
        uint16_t type=props[i].type;
        if(desc) {
            put(d,code,2); put(d,type,2); put(d,in->accept && code==0xdc07,1);
            put(d,0,type==0xffff?1:1u<<(type/2-1));
            put(d,0,4); put(d,0,1);
        } else {
            if(!handle || handle>in->count) return 0x2009;
            const Receipt *obj=in->receipts+handle-1;
            switch(code) {
                case 0xdc01: put(d,STORAGE,4); break;
                case 0xdc02: put(d,obj->format,2); break;
                case 0xdc03: put(d,1,2); break;
                case 0xdc04: put(d,obj->size,8); break;
                case 0xdc07: case 0xdc44: object_name(d,obj); break;
                case 0xdc0b: put(d,0,4); break;
                case 0xdc41: put(d,handle,4); put(d,in->session,4); put(d,0,8); break;
            }
        }
        return 0x2001;
    }
    return 0xa801;
}

static bool storage(Inbox *in,Packet *d) {
    uint64_t free_bytes=0,total=in->download?in->receipts->size:1024*1024;
    if(in->accept) {
        struct statvfs st;
        if(statvfs("sdmc:/",&st)) return false;
        uint64_t unit=st.f_frsize?st.f_frsize:st.f_bsize;
        if(!unit || st.f_blocks>UINT64_MAX/unit || st.f_bavail>st.f_blocks) return false;
        total=unit*st.f_blocks;
        free_bytes=unit*st.f_bavail;
    }
    put(d,3,2); put(d,2,2); put(d,in->accept?0:1,2);
    put(d,total,8); put(d,free_bytes,8); put(d,in->accept?RECEIPTS-in->count:0,4);
    str16(d,in->label); str16(d,in->download?"BRBACKUP":"BRINBOX");
    return true;
}
