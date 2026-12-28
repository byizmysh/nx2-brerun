// SPDX-License-Identifier: GPL-2.0-only
#include "art_download.h"
#include "art_inbox.h"
#include "folder_art.h"
#include "settings.h"
#include "library_cards.h"
#include <curl/curl.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { char *bytes; size_t used, limit; bool oversized; BrArtRequest *request; } Buffer;

static size_t append_data(char *src,size_t stride,size_t count,void *user) {
    Buffer *b=user;
    if (!stride || atomic_load(&b->request->cancel)) return 0;
    if (count>(b->limit-b->used)/stride) { b->oversized=true; return 0; }
    size_t n=stride*count;
    memcpy(b->bytes+b->used,src,n);
    b->used+=n;
    return n;
}

static int progress(void *context,curl_off_t down,curl_off_t now,curl_off_t up,curl_off_t sent) {
    (void)down; (void)now; (void)up; (void)sent;
    return atomic_load(&((BrArtRequest*)context)->cancel);
}

static long get(CURL *curl, Buffer *b,const char *url,size_t limit) {
    if (atomic_load(&b->request->cancel)) return 0;
    b->used=0; b->limit=limit; b->oversized=false;
    long status=0;
    if (curl_easy_setopt(curl,CURLOPT_URL,url)!=CURLE_OK ||
        curl_easy_setopt(curl,CURLOPT_MAXFILESIZE_LARGE,(curl_off_t)limit)!=CURLE_OK) return 0;
    CURLcode rc=curl_easy_perform(curl);
    if (rc==CURLE_FILESIZE_EXCEEDED || b->oversized) return -1;
    if (rc!=CURLE_OK || curl_easy_getinfo(curl,CURLINFO_RESPONSE_CODE,&status)!=CURLE_OK) return 0;
    return status;
}

static bool configure(CURL *curl, Buffer *b) {
    return curl_easy_setopt(curl,CURLOPT_WRITEFUNCTION,append_data)==CURLE_OK &&
        curl_easy_setopt(curl,CURLOPT_WRITEDATA,b)==CURLE_OK &&
        curl_easy_setopt(curl,CURLOPT_CONNECTTIMEOUT,5L)==CURLE_OK &&
        curl_easy_setopt(curl,CURLOPT_TIMEOUT,14L)==CURLE_OK &&
        curl_easy_setopt(curl,CURLOPT_NOSIGNAL,1L)==CURLE_OK &&
        curl_easy_setopt(curl,CURLOPT_USERAGENT,"NX2-BreRun/1.1")==CURLE_OK &&
        curl_easy_setopt(curl,CURLOPT_XFERINFOFUNCTION,progress)==CURLE_OK &&
        curl_easy_setopt(curl,CURLOPT_XFERINFODATA,b->request)==CURLE_OK &&
        curl_easy_setopt(curl,CURLOPT_NOPROGRESS,0L)==CURLE_OK;
}

#include "cover_fetch.inc"

// Keep all local reads and image decoding on the art worker. The UI owns
// the picker between joins, including the exact bytes it has previewed.
void br_art_clear(BrArtPicker *p) {
    free(p->files);
    free(p->data);
    cover_clear(&p->preview);
    *p=(BrArtPicker){0};
}

static bool safe_name(const char *name) {
    return *name && *name!='.' && !strpbrk(name,"/:\\") && strlen(name)<256 &&
        br_card_label(name,strlen(name)+1);
}

static bool image_name(const char *name) {
    const char *ext=strrchr(name,'.');
    return ext && (!strcasecmp(ext,".jpg") || !strcasecmp(ext,".jpeg") || !strcasecmp(ext,".png"));
}

static bool art_directory(char path[1024],const char *root,const char *subdir) {
    if (!*root) return false;
    int n=snprintf(path,1024,"%s%s%s",root,*subdir?"/":"",subdir);
    if (n<=0 || n>=1024 || *subdir=='/' || strchr(subdir,':') || strchr(subdir,'\\')) return false;
    char *part=path+(path[0]=='/' ? 1 : !strncmp(path,"sdmc:/",6) ? 6 : 0);
    for (;;) {
        char *end=strchr(part,'/');
        if (end) *end=0;
        struct stat st;
        bool ok=*part && strcmp(part,".") && strcmp(part,"..") && !lstat(path,&st) && S_ISDIR(st.st_mode);
        if (!ok) return false;
        if (!end) return true;
        *end='/';
        part=end+1;
    }
}

static int file_order(const void *a,const void *b) {
    const BrArtFile *x=a,*y=b;
    if (x->match!=y->match) return x->match ? -1 : 1;
    if (x->folder!=y->folder) return x->folder ? -1 : 1;
    int order=strcasecmp(x->name,y->name);
    return order ? order : strcmp(x->name,y->name);
}

static void list_images(BrArtRequest *r,const char *base) {
    BrArtPicker *p=r->picker;
    char id[17];
    snprintf(id,sizeof id,"%016llX",(unsigned long long)r->id);
    BrArtFile *files=calloc(BR_LOCAL_LIMIT,sizeof *files);
    if (!files) { r->status="Not enough memory for the image list."; return; }
    DIR *directory=opendir(base);
    unsigned count=0,visited=0;
    bool ok=directory!=NULL;
    while (ok && !atomic_load(&r->cancel)) {
        errno=0;
        struct dirent *e=readdir(directory);
        if (!e) { ok=!errno; break; }
        if (++visited>16384) { ok=false; break; }
        if (!safe_name(e->d_name)) continue;
        char path[1024];
        int n=snprintf(path,sizeof path,"%s/%s",base,e->d_name);
        if (n<0 || n>=(int)sizeof path) continue;
        struct stat st;
        if (lstat(path,&st)) { ok=false; break; }
        bool folder=S_ISDIR(st.st_mode);
        if (folder && strlen(r->subdir)+strlen(e->d_name)+1>=sizeof p->subdir) continue;
        if (!folder && (!S_ISREG(st.st_mode) || !image_name(e->d_name) ||
            st.st_size<=0 || st.st_size>COVER_BYTES_LIMIT)) continue;
        if (count==BR_LOCAL_LIMIT) { ok=false; break; }
        BrArtFile *file=&files[count++];
        strcpy(file->name,e->d_name);
        file->folder=folder;
        file->match=!folder && !strncasecmp(file->name,id,16) && file->name[16]=='.' &&
            strrchr(file->name,'.')==file->name+16;
    }
    if (directory && closedir(directory)) ok=false;
    if (!ok || atomic_load(&r->cancel)) {
        if (count==BR_LOCAL_LIMIT || visited>16384) r->status="Too many files. Use smaller folders (up to 512 items).";
        free(files);
        return;
    }
    qsort(files,count,sizeof *files,file_order);
    br_art_clear(p);
    strcpy(p->subdir,r->subdir);
    p->title=r->id;
    p->files=files;
    p->count=count;
    r->status=NULL;
}

static bool read_image(const char *path,Buffer *b,size_t *size) {
    struct stat st,actual;
    if (lstat(path,&st) || !S_ISREG(st.st_mode) || st.st_size<=0 || st.st_size>COVER_BYTES_LIMIT) return false;
    int flags=O_RDONLY;
#ifdef O_NOFOLLOW
    flags|=O_NOFOLLOW;
#endif
    int fd=open(path,flags);
    if (fd<0) return false;
    FILE *f=fdopen(fd,"rb");
    if (!f) { close(fd); return false; }
    *size=(size_t)st.st_size;
    bool ok=!fstat(fd,&actual) && S_ISREG(actual.st_mode) && st.st_ino==actual.st_ino &&
        st.st_dev==actual.st_dev && fread(b->bytes,1,*size,f)==*size && fgetc(f)==EOF && !ferror(f);
    return !fclose(f) && ok;
}

#include "art_inbox.inc"

static void local(BrArtRequest *r,Buffer *b) {
    BrArtPicker *p=r->picker;
    r->status="Cannot read this folder. Check the SD card.";
    char base[1024],path[1024];
    if (!p || !r->id || !art_directory(base,r->dir,r->local==BR_LOCAL_SCAN ? r->subdir : p->subdir)) return;
    if (r->local==BR_LOCAL_SCAN) { list_images(r,base); return; }
    r->status="Check the image and try again.";
    if (p->title!=r->id || r->selected>=p->count) return;
    const BrArtFile *file=p->files+r->selected;
    if (file->folder || !safe_name(file->name) || !image_name(file->name)) return;
    int n=snprintf(path,sizeof path,"%s/%s",base,file->name);
    size_t bytes;
    if (n<=0 || n>=(int)sizeof path || !read_image(path,b,&bytes) || atomic_load(&r->cancel)) return;
    if (r->local==BR_LOCAL_PREVIEW && !p->data) {
        if (!cover_decode(&p->preview,b->bytes,bytes)) return;
        p->wide=br_image_wide(b->bytes,bytes);
        p->data=(unsigned char *)b->bytes;
        b->bytes=NULL;
        p->size=bytes;
        p->selected=r->selected;
        r->status=NULL;
    } else if ((r->local==BR_LOCAL_APPLY || r->local==BR_LOCAL_BACKGROUND) &&
               p->data && p->preview.pixels && p->selected==r->selected) {
        if (bytes!=p->size || memcmp(b->bytes,p->data,bytes)) {
            r->status="File changed. Preview it again.";
            return;
        }
        if (r->local==BR_LOCAL_BACKGROUND) {
            r->result=apply_background(r,b);
            r->status=r->result ? "Focus background saved." : "Cannot save the background. Check free space.";
            return;
        }
        r->result=br_card_import(r->dir,p->data,p->size);
        r->status=r->result ? "Cover saved." : "Cannot save this cover. Check free space.";
    }
}

#include "art_batch.inc"

void br_art_download(void *request) {
    BrArtRequest *r=request;
    Buffer b={.request=r, .bytes=malloc(2*COVER_BYTES_LIMIT)};
    r->status="Not enough memory to read this cover.";
    if (b.bytes && !atomic_load(&r->cancel)) {
        if (r->local) local(r,&b);
        else if (curl_global_init(CURL_GLOBAL_DEFAULT)==CURLE_OK) {
            CURL *curl=curl_easy_init();
            if (curl && r->batch) art_batch(r,&b,curl);
            else if (curl) fetch(r,&b,curl);
            else r->status="Could not open HTTPS.";
            curl_easy_cleanup(curl);
            curl_global_cleanup();
        } else r->status="Cannot start HTTPS.";
    }
    free(b.bytes);
    atomic_store(&r->finished,true);
}

#include "release_check.h"

static int release_progress(void *arg,curl_off_t down,curl_off_t received,curl_off_t up,curl_off_t sent) {
    (void)down; (void)received; (void)up; (void)sent;
    return atomic_load(&((BrReleaseRequest *)arg)->cancel);
}

// A single, user-initiated HEAD request. No library details or identifiers.
void br_release_check(void *arg) {
    BrReleaseRequest *r=arg;
    r->failure="Could not reach GitHub. Check Wi-Fi and the clock.";
    if (!atomic_load(&r->cancel) && curl_global_init(CURL_GLOBAL_DEFAULT)==CURLE_OK) {
        CURL *c=curl_easy_init();
        if (c) {
            if (curl_easy_setopt(c,CURLOPT_URL,BR_RELEASE_ROOT "latest")==CURLE_OK &&
                curl_easy_setopt(c,CURLOPT_NOBODY,1L)==CURLE_OK &&
                curl_easy_setopt(c,CURLOPT_FOLLOWLOCATION,0L)==CURLE_OK &&
                curl_easy_setopt(c,CURLOPT_USERAGENT,"NX2-BreRun/1.1")==CURLE_OK &&
                curl_easy_setopt(c,CURLOPT_NOSIGNAL,1L)==CURLE_OK &&
                curl_easy_setopt(c,CURLOPT_CONNECTTIMEOUT,5L)==CURLE_OK &&
                curl_easy_setopt(c,CURLOPT_TIMEOUT,10L)==CURLE_OK &&
                curl_easy_setopt(c,CURLOPT_XFERINFOFUNCTION,release_progress)==CURLE_OK &&
                curl_easy_setopt(c,CURLOPT_XFERINFODATA,r)==CURLE_OK &&
                curl_easy_setopt(c,CURLOPT_NOPROGRESS,0L)==CURLE_OK &&
                !atomic_load(&r->cancel) && curl_easy_perform(c)==CURLE_OK) {
                long code=0;
                char *url=NULL;
                r->failure="GitHub returned no recognized release tag.";
                if (curl_easy_getinfo(c,CURLINFO_RESPONSE_CODE,&code)==CURLE_OK &&
                    curl_easy_getinfo(c,CURLINFO_REDIRECT_URL,&url)==CURLE_OK &&
                    br_release_tag(r->tag,code,url)) r->failure=NULL;
                else if (code==403 || code==429) r->failure="GitHub request limit reached. Try later.";
            }
            curl_easy_cleanup(c);
        }
        curl_global_cleanup();
    }
    atomic_store(&r->finished,true);
}
