// SPDX-License-Identifier: GPL-2.0-only
// Standard hbmenu applications. No changes to hbmenu's config or launcher.
#define _POSIX_C_SOURCE 200809L
#include "hb_shortcuts.h"
#include "install_layout.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

#define HB_ROOT "sdmc:/switch/"
#define HB_TEMP KAIHEN_APP_ROOT "/.hb-card.stage"
#define HB_OLD KAIHEN_APP_ROOT "/.hb-card.previous"
#define HB_MARK KAIHEN_APP_ROOT "/.hb-cards"
enum { HB_MAX = 2*1024*1024, SIDE = 256 };
extern const unsigned char br_hb_start[], br_hb_end[], br_hb_icon[], br_hb_icon_end[];

// The footer belongs to BreRun. Stock hbmenu reads only ASET, the icon and NACP.
// Keep the checksum last and cover the entire NRO before replacing or removing it.
typedef struct {
    char magic[8];
    IzShortcut game;
    uint64_t art;
    uint32_t program, checksum;
} Footer;
_Static_assert(sizeof(Footer)==280,"hbmenu shortcut v1 layout");

static void path_for(char path[128], const char *id) {
    snprintf(path,128,HB_ROOT BR_HB_PREFIX "%s.nro",id);
}

static bool inspect(const char *path, const char *id, Footer *out, bool verify, uint32_t program_crc) {
    struct stat st;
    if (lstat(path,&st)) return false;
    if (!S_ISREG(st.st_mode) || st.st_size<0x4000+(off_t)sizeof *out+128 || st.st_size>HB_MAX) {
        errno=EINVAL;
        return false;
    }
    FILE *file=fopen(path,"rb");
    if (!file) { errno=EIO; return false; }
    bool ok=!fseek(file,st.st_size-sizeof *out,SEEK_SET) && fread(out,1,sizeof *out,file)==sizeof *out &&
        !memcmp(out->magic,"BRHBC01\n",8) && iz_shortcut_valid(&out->game) && out->game.available &&
        (!id || !strcmp(out->game.id,id));
    // On background refresh, check the header and asset bounds of a matching
    // template without rereading hundreds of KiB per card. Older templates
    // must still pass full verification before replacement or removal.
    if (ok && !verify && out->program==program_crc) {
        unsigned char header[128];
        uint64_t asset[7];
        const size_t program=br_hb_end-br_hb_start;
        const size_t overhead=program+sizeof asset+0x4000+sizeof *out;
        ok=program>=sizeof header && (size_t)st.st_size>overhead &&
           !fseek(file,0,SEEK_SET) && fread(header,1,sizeof header,file)==sizeof header &&
           !memcmp(header,br_hb_start,sizeof header) &&
           !fseek(file,program,SEEK_SET) && fread(asset,1,sizeof asset,file)==sizeof asset &&
           asset[0]==UINT64_C(0x54455341) && asset[1]==sizeof asset &&
           asset[2]==(size_t)st.st_size-overhead && asset[3]==sizeof asset+asset[2] &&
           asset[4]==0x4000 && !asset[5] && !asset[6];
    }
    if (ok && verify) {
        unsigned char block[16384];
        uint32_t crc=0;
        ok=!fseek(file,0,SEEK_SET);
        for (size_t left=(size_t)st.st_size-4;ok && left;) {
            size_t n=left>sizeof block ? sizeof block : left;
            ok=fread(block,1,n,file)==n;
            if (ok) crc=crc32(crc,block,n);
            left-=n;
        }
        ok=ok && crc==out->checksum;
    }
    if (ferror(file)) ok=false;
    if (fclose(file)) ok=false;
    if (!ok) errno=EINVAL;
    return ok;
}

bool br_hb_read(const char *id, IzShortcut *entry) {
    if (!iz_shortcut_id(id)) return false;
    char path[128];
    path_for(path,id);
    Footer f;
    if (!inspect(path,id,&f,true,0)) return false;
    *entry=f.game;
    return true;
}

static void be32(unsigned char *p,uint32_t n) {
    for (int i=3;i>=0;i--,n>>=8) p[i]=(unsigned char)n;
}
static size_t chunk(unsigned char *p,const char *type,size_t bytes) {
    be32(p,bytes);
    memcpy(p+4,type,4);
    be32(p+8+bytes,crc32(0,p+4,4+bytes));
    return bytes+12;
}

// hbmenu rejects PNGs of the wrong dimensions. Center-crop cover art once.
static unsigned char *png(const Cover *art,size_t *size) {
    const int side=art->width<art->height ? art->width : art->height;
    if (!art->pixels || side<=0 || art->width>4096 || art->height>4096) return NULL;
    const size_t bytes=SIDE*(1+3*SIDE);
    uLongf room=compressBound(bytes);
    unsigned char *raw=malloc(bytes), *p=malloc(room+64);
    if (!raw || !p) { free(raw); free(p); return NULL; }
    unsigned char *dst=raw;
    for (unsigned y=0;y<SIDE;y++) {
        *dst++=0;
        int row=(art->height-side)/2+y*side/SIDE;
        for (unsigned x=0;x<SIDE;x++,dst+=3) {
            int col=(art->width-side)/2+x*side/SIDE;
            memcpy(dst,art->pixels+4*(row*art->width+col),3);
        }
    }
    memcpy(p,"\x89PNG\r\n\x1a\n",8);
    be32(p+16,SIDE); be32(p+20,SIDE);
    memcpy(p+24,"\x08\x02\0\0\0",5);
    size_t off=8+chunk(p+8,"IHDR",13);
    int status=compress2(p+off+8,&room,raw,bytes,Z_BEST_SPEED);
    free(raw);
    if (status!=Z_OK) { free(p); return NULL; }
    off+=chunk(p+off,"IDAT",room);
    *size=off+chunk(p+off,"IEND",0);
    return p;
}

static bool stage(Footer *footer,const Cover *cover) {
    size_t icon_size=br_hb_icon_end-br_hb_icon;
    unsigned char *icon=cover->pixels ? png(cover,&icon_size) : NULL;
    if (cover->pixels && !icon) return false;
    unsigned char *nacp=calloc(1,0x4000);
    if (!nacp) { free(icon); return false; }
    for (int i=0;i<16;i++) {
        strcpy((char *)nacp+i*0x300,footer->game.title);
        strcpy((char *)nacp+i*0x300+0x200,"NX2 BreRun");
    }
    nacp[0x302c]=nacp[0x302d]=0xff;
    strcpy((char *)nacp+0x3060,footer->game.version[0]?footer->game.version:"BreRun");
    const uint64_t asset[7]={UINT64_C(0x54455341),sizeof asset,icon_size,sizeof asset+icon_size,0x4000,0,0};
    const void *parts[]={br_hb_start,asset,icon?icon:br_hb_icon,nacp,footer};
    const size_t sizes[]={br_hb_end-br_hb_start,sizeof asset,icon_size,0x4000,sizeof *footer-4};
    FILE *f=fopen(HB_TEMP,"wbx");
    bool ok=f!=NULL;
    footer->checksum=0;
    for (int i=0;ok && i<5;i++) {
        footer->checksum=crc32(footer->checksum,parts[i],sizes[i]);
        ok=fwrite(parts[i],1,sizes[i],f)==sizes[i];
    }
    if (ok) ok=fwrite(&footer->checksum,1,4,f)==4 && !fflush(f) && !fsync(fileno(f));
    if (f && fclose(f)) ok=false;
    free(icon); free(nacp);
    Footer actual;
    return ok && inspect(HB_TEMP,footer->game.id,&actual,true,0) && actual.checksum==footer->checksum;
}

static bool recover(void) {
    Footer old,current;
    if (inspect(HB_OLD,NULL,&old,true,0)) {
        char path[128];
        path_for(path,old.game.id);
        if (inspect(path,old.game.id,&current,true,0)) {
            if (unlink(HB_OLD)) return false;
        } else if (errno!=ENOENT || rename(HB_OLD,path)) return false;
    } else if (errno!=ENOENT) return false;
    // Only BreRun's reserved scratch file may be incomplete.
    struct stat st;
    if (lstat(HB_TEMP,&st)) return errno==ENOENT;
    return S_ISREG(st.st_mode) && !unlink(HB_TEMP);
}

static bool publish(const BrHbCard *card,uint32_t program,BrHbArtwork artwork,void *ctx,bool verify,BrHbResult *result) {
    char path[128];
    path_for(path,card->game.id);
    Footer current, next={.magic="BRHBC01\n",.game=card->game,.art=card->art,.program=program};
    bool exists=inspect(path,card->game.id,&current,verify,program);
    if (!exists && errno!=ENOENT) return false;
    if (exists && !memcmp(&current,&next,sizeof next-4)) { result->unchanged++; return true; }
    if (exists && !verify && !inspect(path,card->game.id,&current,true,0)) return false;
    Cover cover={0};
    if (artwork) artwork(ctx,card->index,&cover);
    bool ok=stage(&next,&cover);
    cover_clear(&cover);
    if (!ok) return false;
    if (exists && rename(path,HB_OLD)) return false;
    if (rename(HB_TEMP,path)) {
        if (exists) rename(HB_OLD,path);
        return false;
    }
    result->published++;
    return !exists || !unlink(HB_OLD);
}

static int order(const void *a,const void *b) {
    return strcmp(((const BrHbCard *)a)->game.id,((const BrHbCard *)b)->game.id);
}

bool br_hb_pending(void) {
    struct stat st;
    return !lstat(HB_MARK,&st) && S_ISREG(st.st_mode);
}

BrHbResult br_hb_sync(BrHbCard *cards,size_t count,bool enable,bool prune,bool verify,
                      BrHbArtwork artwork,void *ctx,const atomic_bool *cancel) {
    BrHbResult result={0};
    if (atomic_load(cancel)) return result;
    if (!br_hb_pending()) {
        if (!enable) return result;
        struct stat st;
        if (!lstat(HB_TEMP,&st) || errno!=ENOENT || !lstat(HB_OLD,&st) || errno!=ENOENT) {
            result.errors++;
            return result;
        }
        FILE *f=fopen(HB_MARK,"wbx");
        if (!f || fclose(f)) { result.errors++; return result; }
    }
    if (!recover()) { result.errors++; return result; }
    if (!enable) count=0;
    for (size_t i=0;i<count;i++)
        if (!iz_shortcut_valid(&cards[i].game) || !cards[i].game.available) { result.errors++; return result; }
    if (count>1) qsort(cards,count,sizeof *cards,order);
    uint32_t program=crc32(0,br_hb_start,br_hb_end-br_hb_start);
    for (size_t i=0;i<count;) {
        if (atomic_load(cancel)) return result;
        size_t end=i+1;
        while (end<count && !order(cards+i,cards+end)) end++;
        if (end!=i+1) result.skipped+=end-i;
        else if (!publish(cards+i,program,artwork,ctx,verify,&result)) {
            result.errors++;
            if (!recover()) return result;
        }
        i=end;
    }
    if (result.errors || !prune || atomic_load(cancel)) return result;
    DIR *dir=opendir(HB_ROOT);
    if (!dir) { result.errors++; return result; }
    while (!atomic_load(cancel)) {
        errno=0;
        struct dirent *de=readdir(dir);
        if (!de) { if (errno) result.errors++; break; }
        const char *name=de->d_name;
        if (strncmp(name,BR_HB_PREFIX,sizeof BR_HB_PREFIX-1)) continue;
        const char *id=name+sizeof BR_HB_PREFIX-1;
        if (strlen(id)!=36 || strcmp(id+32,".nro")) continue;
        BrHbCard key={0};
        memcpy(key.game.id,id,32);
        if (!iz_shortcut_id(key.game.id) || (count && bsearch(&key,cards,count,sizeof key,order))) continue;
        char path[128];
        path_for(path,key.game.id);
        Footer f;
        if (!inspect(path,key.game.id,&f,true,0)) { result.skipped++; continue; }
        if (unlink(path)) result.errors++;
        else result.removed++;
    }
    if (closedir(dir)) result.errors++;
    if (!enable && !result.errors && !atomic_load(cancel) && unlink(HB_MARK)) result.errors++;
    return result;
}
