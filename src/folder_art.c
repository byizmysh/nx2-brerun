// SPDX-License-Identifier: GPL-2.0-only
#include "folder_art.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_DDS
#define STBI_NO_PVR
#define STBI_NO_PKM
#define STBI_NO_QOI
#define STBI_NO_EXT
#define STBI_MAX_DIMENSIONS 2048
#include <stb_image.h>

bool br_image_wide(const void *data, size_t size) {
    int w,h,channels;
    return data && size && size<=COVER_BYTES_LIMIT &&
           stbi_info_from_memory(data,(int)size,&w,&h,&channels) && br_focus_size(w,h);
}

// Keep one small RGBA tile per visible collection. Weight colors by alpha
// before averaging so transparent edges don't acquire a dark outline.
static bool thumbnail(const Cover *src, Cover *out) {
    enum { SIDE=72, RADIUS=14 };
    unsigned char *pixels=malloc(SIDE*SIDE*4);
    if (!pixels) return false;
    bool visible=false;
    const int w=src->width;
    for (int y=0;y<SIDE;y++) for (int x=0;x<SIDE;x++) {
        const int x0=x*w/SIDE, x1=(x+1)*w/SIDE;
        const int y0=y*w/SIDE, y1=(y+1)*w/SIDE;
        unsigned r=0,g=0,b=0,a=0,n=0;
        for (int j=y0;j<y1 || j==y0;j++) for (int i=x0;i<x1 || i==x0;i++) {
            const unsigned char *p=src->pixels+4*(j*w+i);
            r+=p[0]*p[3]; g+=p[1]*p[3]; b+=p[2]*p[3]; a+=p[3]; n++;
        }
        int dx=RADIUS-(x<SIDE/2 ? x : SIDE-1-x);
        int dy=RADIUS-(y<SIDE/2 ? y : SIDE-1-y);
        unsigned coverage=16;
        if (dx>0 && dy>0) {
            coverage=0;
            for (int i=1;i<8;i+=2) for (int j=1;j<8;j+=2) {
                int u=dx*8-i,v=dy*8-j;
                coverage+=u*u+v*v<=RADIUS*RADIUS*64;
            }
        }
        unsigned char *p=pixels+4*(y*SIDE+x);
        p[0]=a ? r/a : 0; p[1]=a ? g/a : 0; p[2]=a ? b/a : 0;
        p[3]=(a*coverage+n*8)/(n*16);
        visible|=p[3]!=0;
    }
    if (!visible) { free(pixels); return false; }
    cover_clear(out);
    *out=(Cover){pixels,SIDE,SIDE};
    return true;
}

// Check the original dimensions before the shared decoder scales the image.
// A 1023 x 1024 rectangle, for example, would otherwise become 512 x 512.
static bool read_square(const char *path, size_t size, Cover *src) {
    unsigned char *data=malloc(size);
    if (!data) return false;
    FILE *f=fopen(path,"rb");
    bool ok=f && fread(data,1,size,f)==size && fgetc(f)==EOF && !ferror(f);
    if (f && fclose(f)) ok=false;
    int width,height,channels;
    ok=ok && stbi_info_from_memory(data,(int)size,&width,&height,&channels) && width==height &&
        cover_decode(src,data,size) && src->width==src->height;
    free(data);
    return ok;
}

static bool read_tile(const char *dir,const char *stem,Cover *out) {
    char path[512];
    const size_t n=strlen(dir);
    if (n>=sizeof path) return false;
    memcpy(path,dir,n);
    struct stat s;
    const char *const ext[]={"png","jpg"};
    for (unsigned i=0;i<2;++i) {
        size_t left=sizeof path-(size_t)n;
        int k=snprintf(path+n,left,"/%s.%s",stem,ext[i]);
        if (k<0 || (size_t)k>=left) return false;
        if (lstat(path,&s) || !S_ISREG(s.st_mode) || s.st_size<=0 || s.st_size>COVER_BYTES_LIMIT) continue;
        Cover src={0};
        bool loaded=read_square(path,(size_t)s.st_size,&src) && thumbnail(&src,out);
        cover_clear(&src);
        if (loaded) return true;
    }
    return false;
}

bool br_folder_read(const char *dir,unsigned scope,const char *name,Cover *out) {
    struct stat s;
    const char *subdir=br_folder_subdir(scope);
    char stem[48], path[512];
    if (!subdir || !dir || !*dir || !out || !br_folder_stem(stem,name) ||
        lstat(dir,&s) || !S_ISDIR(s.st_mode)) return false;
    int n=snprintf(path,sizeof path,"%s/folders",dir);
    if (n<0 || (size_t)n>=sizeof path || lstat(path,&s) || !S_ISDIR(s.st_mode)) return false;
    // Check the section directory without a trailing slash. Missing or
    // unusable overrides fall back to the existing shared PNG / JPEG.
    if (*subdir) {
        size_t length=strlen(subdir)-1;
        if ((size_t)n+length+2<=sizeof path) {
            path[n]='/';
            memcpy(path+n+1,subdir,length);
            path[n+1+length]=0;
            if (!lstat(path,&s) && S_ISDIR(s.st_mode) && read_tile(path,stem,out)) return true;
            path[n]=0;
        }
    }
    return read_tile(path,stem,out);
}

void br_folder_bind(BrFolderPage *page,unsigned scope,const char *const *names) {
    const bool section=page->scope!=scope;
    bool changed=section || page->visible!=(names!=NULL);
    if (!names && !changed) return;
    for (unsigned i=0;i<BR_SHELF_SIZE;++i) {
        BrFolderTile *tile=&page->tiles[i];
        const char *name=names && names[i] ? names[i] : "";
        if (strnlen(name,sizeof tile->name)==sizeof tile->name) name="";
        if (!section && !strcmp(tile->name,name)) continue;
        changed=true;
        cover_clear(&tile->image);
        strcpy(tile->name,name);
        tile->checked=false;
    }
    if (changed) ++page->generation;
    page->scope=scope;
    page->visible=names!=NULL;
}

bool br_folder_accept(BrFolderPage *page, uint64_t generation, unsigned pos, Cover *result) {
    if (!page->visible || page->generation!=generation || pos>=BR_SHELF_SIZE) return false;
    BrFolderTile *tile=&page->tiles[pos];
    if (!tile->name[0] || tile->checked) return false;
    tile->checked=true;
    if (!result->pixels) return false;
    tile->image=*result;
    *result=(Cover){0};
    return true;
}

// Focus artwork is optional and never replaces a cover or enters the icon cache.
bool br_focus_read(const char *dir,uint64_t id,Cover *out) {
    char path[592];
    struct stat st;
    if (!dir || !*dir || !id || !out || lstat(dir,&st) || !S_ISDIR(st.st_mode)) return false;
    int n=snprintf(path,sizeof path,"%s/banners",dir);
    if (n<0 || (size_t)n+34>=sizeof path || lstat(path,&st) || !S_ISDIR(st.st_mode)) return false;
    const char *types[]={"focus","focus.previous","jpg","png"};
    for (unsigned i=0;i<sizeof types/sizeof *types;i++) {
        snprintf(path+n,sizeof path-n,"/%016llX.%s",(unsigned long long)id,types[i]);
        if (lstat(path,&st) || !S_ISREG(st.st_mode) || st.st_size<1 || st.st_size>COVER_BYTES_LIMIT) continue;
        size_t size=(size_t)st.st_size;
        unsigned char *data=malloc(size);
        if (!data) return false;
        FILE *file=fopen(path,"rb");
        int w=0,h=0,ch=0;
        bool ok=file && fread(data,1,size,file)==size && fgetc(file)==EOF && !ferror(file);
        if (file && fclose(file)) ok=false;
        ok=ok && stbi_info_from_memory(data,(int)size,&w,&h,&ch) &&
           br_focus_size(w,h);
        unsigned char *pixels=ok?stbi_load_from_memory(data,(int)size,&w,&h,&ch,4):NULL;
        free(data);
        if (!pixels) continue;
        cover_clear(out);
        *out=(Cover){pixels,w,h};
        return true;
    }
    return false;
}
