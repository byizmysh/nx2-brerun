// SPDX-License-Identifier: GPL-2.0-only
// Included by save_backup.c to reuse the same ZIP writer, receipt checks and
// exclusive publication as the USB path. There is no live slot writer here.
#include "save_dav.h"
#include "checked_file_io.h"
#include <curl/curl.h>
#include <expat.h>

#define DAV_BASE "sdmc:/BreRun"
#define DAV_CA DAV_BASE "/webdav-ca.pem"

typedef struct {
    char url[448],user[128],password[256];
    bool ca,automatic;
} DavConfig;

static void dav_wipe(void *memory,size_t bytes) {
    volatile unsigned char *p=memory;
    while (bytes--) *p++=0;
}

static bool dav_config(DavConfig *cfg) {
    if (!return_directory(DAV_BASE)) return false;
    FILE *f=snapshot_open_read(DAV_BASE "/webdav.cfg");
    if (!f) return false;
    char raw[1024];
    size_t n=fread(raw,1,sizeof raw,f);
    bool ok=n && n<sizeof raw && feof(f) && !ferror(f) && !memchr(raw,0,n);
    if (fclose(f)) ok=false;
    if (ok) {
        bool configured=false;
        raw[n]=0;
        char *next=NULL;
        for (char *line=strtok_r(raw,"\r\n",&next);line;line=strtok_r(NULL,"\r\n",&next)) {
            if (*line=='#') continue;
            char *value=strchr(line,'=');
            if (!value || !value[1]) { ok=false; break; }
            *value++=0;
            if (!strcmp(line,"url") && !*cfg->url && strlen(value)<sizeof cfg->url)
                strcpy(cfg->url,value);
            else if (!strcmp(line,"user") && !*cfg->user && strlen(value)<sizeof cfg->user && !strchr(value,':'))
                strcpy(cfg->user,value);
            else if (!strcmp(line,"password") && !*cfg->password && strlen(value)<sizeof cfg->password)
                strcpy(cfg->password,value);
            else if (!strcmp(line,"direct_auto") && !configured && (!strcmp(value,"0") || !strcmp(value,"1"))) {
                cfg->automatic=value[0]=='1';
                configured=true;
            } else { ok=false; break; }
        }
    }
    dav_wipe(raw,sizeof raw);
    const char *url=cfg->url;
    if (!ok || !!*cfg->user!=!!*cfg->password || strncmp(url,"https://",8) ||
        !url[8] || url[8]=='/' || url[strlen(url)-1]!='/' ||
        strpbrk(url,"@?#\\") || strstr(url+8,"//") || strstr(url,"/../") || strstr(url,"/./")) return false;
    for (const unsigned char *p=(const unsigned char *)url;*p;p++)
        if (*p<=32 || *p>=127) return false;
    struct stat st;
    if (!lstat(DAV_CA,&st)) {
        if (!S_ISREG(st.st_mode) || st.st_size<=0 || st.st_size>65536) return false;
        cfg->ca=true;
    } else if (errno!=ENOENT) return false;
    return true;
}

bool br_dav_endpoint(BrSaveDav *dav) {
    DavConfig cfg={0};
    bool ok=dav_config(&cfg);
    dav->automatic=ok && cfg.automatic;
    if (ok) strcpy(dav->endpoint,cfg.url);
    else dav->endpoint[0]=0;
    dav_wipe(&cfg,sizeof cfg);
    return ok;
}

void br_dav_clear(BrSaveDav *dav) {
    free(dav->names);
    dav->names=NULL;
    dav->count=dav->index=0;
    dav->endpoint[0]=0;
}

static bool dav_name(uint64_t title,const char *name,char leaf[32]) {
    char prefix[18];
    snprintf(prefix,sizeof prefix,"%016" PRIX64 "-",title);
    if (strlen(name)!=DAV_NAME_SIZE-1 || strncmp(name,prefix,17) || name[44]!='-' ||
        strspn(name+45,"0123456789abcdef")!=64 || strcmp(name+109,".zip")) return false;
    memcpy(leaf,name+17,27);
    leaf[27]=0;
    return folder_leaf(leaf) || direct_dav_leaf(leaf);
}

static int dav_order(const void *a,const void *b) {
    int order=strncmp((const char *)b+24,(const char *)a+24,20);
    return order ? order : strcmp(b,a);
}

// A listing may only contribute a validated basename, never a request URL.
typedef struct {
    BrSaveDav *view;
    uint64_t title;
    XML_Parser parser;
    unsigned depth;
    bool response,href;
    char text[640];
    size_t used;
} DavList;

static void XMLCALL dav_start(void *arg,const char *tag,const char **attrs) {
    (void)attrs;
    DavList *list=arg;
    ++list->depth;
    if ((list->depth==1 && strcmp(tag,"DAV:|multistatus")) || list->depth>24 || list->href) {
        XML_StopParser(list->parser,XML_FALSE);
    } else if (list->depth==2) list->response=!strcmp(tag,"DAV:|response");
    else if (list->depth==3 && list->response && !strcmp(tag,"DAV:|href")) {
        list->href=true;
        list->used=0;
    }
}

static void XMLCALL dav_text(void *arg,const char *data,int bytes) {
    DavList *list=arg;
    if (!list->href) return;
    if ((size_t)bytes>=sizeof list->text-list->used) { XML_StopParser(list->parser,XML_FALSE); return; }
    memcpy(list->text+list->used,data,bytes);
    list->used+=bytes;
}

static void XMLCALL dav_end(void *arg,const char *tag) {
    (void)tag;
    DavList *list=arg;
    if (list->depth--!=3 || !list->href) return;
    list->href=false;
    list->text[list->used]=0;
    BrSaveDav *view=list->view;
    const char *base=view->endpoint,*path=strchr(base+8,'/');
    const char *name=list->text;
    if (!strncmp(name,base,strlen(base))) name+=strlen(base);
    else if (!strncmp(name,path,strlen(path))) name+=strlen(path);
    char leaf[32];
    if (!dav_name(list->title,name,leaf)) return;
    if (view->count==DAV_MAX_FILES) { XML_StopParser(list->parser,XML_FALSE); return; }
    strcpy(view->names[view->count++],name);
}

static void XMLCALL dav_doctype(void *arg,const char *name,const char *id,const char *public_id,int subset) {
    (void)name; (void)id; (void)public_id; (void)subset;
    XML_StopParser(((DavList *)arg)->parser,XML_FALSE);
}

typedef struct {
    const atomic_bool *stop;
    FILE *file;
    uint64_t limit,received;
    DavList *list;
    bool compare;
} DavSink;

static size_t dav_receive(char *data,size_t size,size_t count,void *arg) {
    DavSink *sink=arg;
    size_t bytes=size*count;
    if (atomic_load(sink->stop) || bytes>sink->limit-sink->received) return 0;
    if (sink->list) {
        if (XML_Parse(sink->list->parser,data,(int)bytes,XML_FALSE)!=XML_STATUS_OK) return 0;
    } else if (sink->compare) {
        unsigned char local[CURL_MAX_WRITE_SIZE];
        if (bytes>sizeof local || fread(local,1,bytes,sink->file)!=bytes || memcmp(local,data,bytes)) return 0;
    } else if (sink->file && fwrite(data,1,bytes,sink->file)!=bytes) return 0;
    sink->received+=bytes;
    return bytes;
}

static int dav_progress(void *arg,curl_off_t total,curl_off_t received,curl_off_t upload,curl_off_t sent) {
    (void)total; (void)received; (void)upload; (void)sent;
    return atomic_load(((DavSink *)arg)->stop);
}

typedef enum { DAV_PROPFIND,DAV_HEAD,DAV_PUT,DAV_GET } DavMethod;
static long dav_request(const DavConfig *cfg,DavMethod method,const char *name,DavSink *sink,
                        FILE *upload,uint64_t size) {
    char url[sizeof cfg->url+DAV_NAME_SIZE];
    int n=snprintf(url,sizeof url,"%s%s",cfg->url,name);
    if (n<1 || n>=(int)sizeof url || atomic_load(sink->stop)) return 0;
    CURL *c=curl_easy_init();
    if (!c) return 0;
    long status=0;
    struct curl_slist *headers=NULL;
#define DAV_SET(opt,val) do { if (curl_easy_setopt(c,CURLOPT_##opt,val)!=CURLE_OK) goto end; } while (0)
    DAV_SET(URL,url);
    DAV_SET(PROXY,"");
    DAV_SET(FOLLOWLOCATION,0L);
    DAV_SET(SSL_VERIFYPEER,1L);
    DAV_SET(SSL_VERIFYHOST,2L);
    if (cfg->ca) DAV_SET(CAINFO,DAV_CA);
    if (*cfg->user) {
        DAV_SET(HTTPAUTH,(long)CURLAUTH_BASIC);
        DAV_SET(USERNAME,cfg->user);
        DAV_SET(PASSWORD,cfg->password);
    }
    DAV_SET(NOSIGNAL,1L);
    DAV_SET(CONNECTTIMEOUT,8L);
    DAV_SET(TIMEOUT,method==DAV_HEAD || method==DAV_PROPFIND ? 30L : 1800L);
    DAV_SET(LOW_SPEED_LIMIT,128L);
    DAV_SET(LOW_SPEED_TIME,15L);
    DAV_SET(XFERINFOFUNCTION,dav_progress);
    DAV_SET(XFERINFODATA,sink);
    DAV_SET(NOPROGRESS,0L);
    DAV_SET(WRITEFUNCTION,dav_receive);
    DAV_SET(WRITEDATA,sink);
    if (method==DAV_HEAD) DAV_SET(NOBODY,1L);
    else if (method==DAV_PROPFIND) {
        headers=curl_slist_append(NULL,"Depth: 1");
        if (!headers) goto end;
        DAV_SET(CUSTOMREQUEST,"PROPFIND");
        DAV_SET(HTTPHEADER,headers);
    } else if (method==DAV_PUT) {
        headers=curl_slist_append(NULL,"If-None-Match: *");
        if (!headers) goto end;
        DAV_SET(HTTPHEADER,headers);
        DAV_SET(UPLOAD,1L);
        DAV_SET(READDATA,upload);
        DAV_SET(INFILESIZE_LARGE,(curl_off_t)size);
    } else DAV_SET(MAXFILESIZE_LARGE,(curl_off_t)sink->limit);
    if (curl_easy_perform(c)!=CURLE_OK || atomic_load(sink->stop) ||
        curl_easy_getinfo(c,CURLINFO_RESPONSE_CODE,&status)!=CURLE_OK) status=0;
end:
#undef DAV_SET
    curl_easy_cleanup(c);
    curl_slist_free_all(headers);
    return status;
}

static const char dav_failure[]="WebDAV failed. Check HTTPS, credentials and the folder. Local saves kept.";
static const char dav_space[]="Cannot prepare the ZIP. Check free space and the SD card.";
static const char dav_mismatch[]="ZIP verification failed. Original exports and slots were kept.";

static const char *dav_list(BrSaveDav *dav,const DavConfig *cfg,uint64_t title,const atomic_bool *stop) {
    // A partial PROPFIND must never displace the list the user reviewed.
    BrSaveDav next={0};
    strcpy(next.endpoint,dav->endpoint);
    next.names=calloc(DAV_MAX_FILES,sizeof *next.names);
    if (!next.names) return "Not enough memory for the WebDAV list.";
    DavList list={.view=&next,.title=title,.parser=XML_ParserCreateNS(NULL,'|')};
    if (!list.parser) { free(next.names); return dav_failure; }
    XML_SetUserData(list.parser,&list);
    XML_SetElementHandler(list.parser,dav_start,dav_end);
    XML_SetCharacterDataHandler(list.parser,dav_text);
    XML_SetStartDoctypeDeclHandler(list.parser,dav_doctype);
    DavSink sink={.stop=stop,.limit=4*1024*1024,.list=&list};
    bool ok=dav_request(cfg,DAV_PROPFIND,"",&sink,NULL,0)==207 &&
        XML_Parse(list.parser,NULL,0,XML_TRUE)==XML_STATUS_OK;
    XML_ParserFree(list.parser);
    if (!ok || atomic_load(stop)) {
        free(next.names);
        return dav->count ? "Refresh failed. Showing the previous backup list." : dav_failure;
    }
    qsort(next.names,next.count,sizeof *next.names,dav_order);
    const char *selected=dav->names && dav->index<dav->count ? dav->names[dav->index] : NULL;
    unsigned unique=0;
    for (unsigned i=0;i<next.count;++i) {
        if (unique && !strcmp(next.names[unique-1],next.names[i])) continue;
        if (selected && !strcmp(selected,next.names[i])) next.index=unique;
        if (i!=unique) strcpy(next.names[unique],next.names[i]);
        ++unique;
    }
    free(dav->names);
    dav->names=next.names;
    dav->count=unique;
    dav->index=next.index;
    return unique ? NULL : "No WebDAV backups for this game.";
}

static bool dav_cancelled(void *arg) {
    return atomic_load((const atomic_bool *)arg);
}

static bool dav_hash(const char *path,const atomic_bool *stop,uint64_t *size,char hex[65],
                     const unsigned char *expected) {
    struct stat st;
    unsigned char digest[32];
    if (lstat(path,&st) || !S_ISREG(st.st_mode) || st.st_size<=0 || (uint64_t)st.st_size>UINT32_MAX ||
        !hash_file_interruptible(path,st.st_size,digest,dav_cancelled,(void *)stop) ||
        (expected && memcmp(expected,digest,sizeof digest))) return false;
    *size=(uint64_t)st.st_size;
    for (unsigned i=0;i<32;i++) snprintf(hex+i*2,3,"%02x",digest[i]);
    return true;
}

static bool dav_queue_safe(const atomic_bool *stop);

static const char *dav_send(BrSaveDav *dav,const DavConfig *cfg,const char *path,
                             const IzSaveFolder *folder,const atomic_bool *stop) {
    char hex[65],name[DAV_NAME_SIZE];
    uint64_t size;
    FILE *out=fopen(path,"wbx");
    if (!out) return dav_space;
    // Check the staged bytes against the ZIP as generated, before any PUT.
    Digest generated={0};
    unsigned char expected[32];
    SavePeer peer={.fd=-1,.stop=stop,.archive=out,.archive_digest=&generated};
    bool built=digest_begin(&generated) && save_stream_zip(&peer,folder);
    if (built) built=digest_end(&generated,expected);
    else digest_discard(&generated);
    if (!durable_file(out) || !built || !dav_hash(path,stop,&size,hex,expected)) return dav_space;
    if (snprintf(name,sizeof name,"%016" PRIX64 "-%s-%s.zip",folder->title,folder->leaf,hex)
           !=DAV_NAME_SIZE-1) return dav_mismatch;
    if (folder->direct) {
        // Building a large archive takes time. Recheck consent before network I/O.
        DavConfig live={0};
        bool enabled=dav_config(&live) && live.automatic && !strcmp(live.url,cfg->url) &&
            !strcmp(live.user,cfg->user) && dav_queue_safe(stop);
        dav_wipe(&live,sizeof live);
        if (!enabled) return "Direct WebDAV paused. Local backup kept.";
    }
    atomic_store(&dav->phase,1);
    // HEAD avoids writing over a pre-existing object. The conditional PUT
    // also protects a concurrent creator between HEAD and PUT.
    DavSink response={.stop=stop,.limit=65536};
    long code=dav_request(cfg,DAV_HEAD,name,&response,NULL,0);
    if (code==404) {
        FILE *in=snapshot_open_read(path);
        if (!in) return dav_space;
        code=dav_request(cfg,DAV_PUT,name,&response,in,size);
        bool read_ok=!ferror(in);
        if (fclose(in) || !read_ok || (code!=201 && code!=412)) return dav_failure;
    } else if (code!=200) return dav_failure;
    atomic_store(&dav->phase,2);
    FILE *in=snapshot_open_read(path);
    if (!in) return dav_space;
    DavSink check={.stop=stop,.file=in,.compare=true,.limit=size};
    bool same=dav_request(cfg,DAV_GET,name,&check,NULL,0)==200 && check.received==size &&
        fgetc(in)==EOF && !ferror(in);
    return !fclose(in) && same ? NULL : dav_mismatch;
}

static const char *dav_fetch(BrSaveDav *dav,const DavConfig *cfg,const char *path,uint64_t title,
                              IzSaveFolder *folder,const atomic_bool *stop) {
    char leaf[32],hex[65];
    if (!dav->names || dav->index>=dav->count || !dav_name(title,dav->names[dav->index],leaf))
        return dav_mismatch;
    const char *name=dav->names[dav->index];
    struct statvfs space;
    if (statvfs("sdmc:/",&space)) return dav_space;
    uint64_t block=space.f_frsize ? space.f_frsize : space.f_bsize;
    if (!block || space.f_bavail<=4) return dav_space;
    uint64_t limit=space.f_bavail-4>UINT32_MAX/block ? UINT32_MAX : (space.f_bavail-4)*block;
    FILE *out=fopen(path,"wbx");
    if (!out) return dav_space;
    DavSink sink={.stop=stop,.file=out,.limit=limit};
    long status=dav_request(cfg,DAV_GET,name,&sink,NULL,0);
    if (!durable_file(out) || status!=200) return dav_failure;
    atomic_store(&dav->phase,2);
    uint64_t size;
    if (!dav_hash(path,stop,&size,hex,NULL) || size!=sink.received || strncmp(name+45,hex,64)) return dav_mismatch;
    if (!iz_save_metadata_begin()) return "Another save operation is in progress.";
    bool ok=direct_dav_leaf(leaf) ? accept_direct_zip(dav->self,title,path,stop,leaf,folder) :
        accept_save_zip(title,path,stop,leaf,folder);
    iz_save_metadata_end();
    return ok ? NULL : "Cannot verify the export. Check free space or a conflicting local export.";
}

const char *br_dav_run(BrSaveDav *dav,BrDavAction action,uint64_t title,
                       IzSaveFolder *folder,const atomic_bool *stop) {
    DavConfig cfg={0};
    const char *error=dav_failure;
    if (!title || (title&0xfff) || ((title>>56)!=1 && (title>>56)!=4) || !folder || !stop ||
        !dav_config(&cfg) || strcmp(cfg.url,dav->endpoint)) {
        dav_wipe(&cfg,sizeof cfg);
        return "Check SD:/BreRun/webdav.cfg and reopen WebDAV.";
    }
    if (!atomic_load(stop) && curl_global_init(CURL_GLOBAL_DEFAULT)==CURLE_OK) {
        if (action==DAV_LIST) error=dav_list(dav,&cfg,title,stop);
        else if (action==DAV_FETCH || (action==DAV_UPLOAD && !folder->external && !folder->direct &&
                 folder->title==title && folder_leaf(folder->leaf) && folder->digest[0])) {
            char stage[PATH_SIZE],path[PATH_SIZE];
            error=dav_space;
            if (create_staging_directory(stage,DAV_BASE,".dav-")) {
                if (join(path,stage,"backup.zip"))
                    error=action==DAV_UPLOAD ? dav_send(dav,&cfg,path,folder,stop) :
                        dav_fetch(dav,&cfg,path,title,folder,stop);
                if (!clear_save_stage(stage)) error="Temporary ZIP cleanup failed. Check the SD card.";
            }
        }
        curl_global_cleanup();
    }
    dav_wipe(&cfg,sizeof cfg);
    return atomic_load(stop) ? "WebDAV canceled. Existing saves kept." : error;
}

#include "save_dav_queue.inc"
