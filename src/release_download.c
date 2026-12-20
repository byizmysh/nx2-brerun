// SPDX-License-Identifier: GPL-2.0-only
// Only public releases of this repository. No credentials, game IDs or local paths.
#include "release_check.h"
#include <curl/curl.h>
#include <json-c/json.h>
#include <stdlib.h>

#define BR_RELEASE_API "https://api.github.com/repos/byizmysh/nx2-brerun/releases"
#define API_LIMIT (1024u*1024u)
static const char unavailable[]="No verified NRO for this release. Try the SD package.";
static const char malformed[]="GitHub returned incomplete release details.";
static const char limited[]="GitHub request limit reached. Try later.";
static const char offline[]="Could not reach GitHub. Check Wi-Fi and the clock.";

static json_object *field(json_object *obj,const char *key,enum json_type type) {
    json_object *v=NULL;
    return obj && json_object_get_type(obj)==json_type_object && json_object_object_get_ex(obj,key,&v) &&
        json_object_is_type(v,type)?v:NULL;
}
static const char *value(json_object *obj,const char *name) {
    json_object *v=field(obj,name,json_type_string);
    const char *s=v?json_object_get_string(v):NULL;
    return s && strlen(s)==(size_t)json_object_get_string_len(v)?s:"";
}

static const char *asset(json_object *item,BrUpdate *offer) {
    json_object *assets=field(item,"assets",json_type_array);
    if (!assets || json_object_array_length(assets)>128) return unavailable;
    char filename[64];
    snprintf(filename,sizeof filename,"nx2-brerun-v%s.nro",offer->version);
    for (size_t i=0;i<json_object_array_length(assets);++i) {
        json_object *a=json_object_array_get_idx(assets,i);
        if (strcmp(value(a,"name"),filename)) continue;
        if (offer->bytes || strcmp(value(a,"state"),"uploaded")) return unavailable;
        json_object *size=field(a,"size",json_type_int);
        int64_t n=size?json_object_get_int64(size):0;
        const char *digest=value(a,"digest");
        if (n<0x5000 || n>BR_NRO_LIMIT || strlen(digest)!=71 || strncmp(digest,"sha256:",7)) return unavailable;
        char line[144];
        int len=snprintf(line,sizeof line,"%s  %s",digest+7,filename);
        if (len<=0 || (size_t)len>=sizeof line || !br_release_manifest(line,(size_t)len,offer)) return unavailable;
        offer->bytes=(uint64_t)n;
    }
    return offer->bytes?NULL:unavailable;
}

// GitHub's tag text and download URL are never used as filesystem paths or arbitrary destinations.
const char *br_release_metadata(BrReleaseRequest *r,const char *data,size_t n) {
    r->offer=(BrUpdate){0};
    r->tag[0]=0;
    if (!data || !n || n>API_LIMIT || memchr(data,0,n)) return malformed;
    json_tokener *parser=json_tokener_new_ex(24);
    if (!parser) return "Not enough memory to check releases.";
    json_tokener_set_flags(parser,JSON_TOKENER_STRICT|JSON_TOKENER_VALIDATE_UTF8);
    json_object *root=json_tokener_parse_ex(parser,data,(int)n);
    bool ok=root && json_tokener_get_error(parser)==json_tokener_success && json_tokener_get_parse_end(parser)==n;
    json_tokener_free(parser);
    bool preview=r->task==BR_PREVIEW;
    bool list=ok && json_object_is_type(root,json_type_array);
    size_t count=list?json_object_array_length(root):1;
    json_object *selected=NULL;
    BrUpdate offer={0};
    const char *result=malformed;
    if (!ok || list!=preview || count>20) goto out;
    for (size_t i=0;i<count;i++) {
        json_object *item=list?json_object_array_get_idx(root,i):root;
        json_object *draft=field(item,"draft",json_type_boolean);
        json_object *pre=field(item,"prerelease",json_type_boolean);
        const char *tag=value(item,"tag_name");
        if (!draft || !pre || json_object_get_boolean(draft) || !!json_object_get_boolean(pre)!=preview ||
            tag[0]!='v' || (!preview && strchr(tag,'-')) || !br_release_newer(tag+1,selected?offer.version:"0.0")) continue;
        selected=item;
        memcpy(offer.version,tag+1,strlen(tag+1)+1);
    }
    if (!selected) {
        if (preview) result="No preview builds among the last 20 releases.";
        goto out;
    }
    strcpy(r->tag,offer.version);
    result=NULL;
    if (br_release_newer(offer.version,IZ_NUP_VERSION)) {
        result=asset(selected,&offer);
        if (!result) r->offer=offer;
    }
out:
    if (root) json_object_put(root);
    return result;
}

#include "checked_file_io.h"

typedef struct {
    BrReleaseRequest *r;
    CURL *curl;
    FILE *file;
    char *data;
    size_t written,limit;
    Digest digest;
    bool write_error;
} Response;

static int interrupted(void *context,curl_off_t down,curl_off_t got,curl_off_t up,curl_off_t sent) {
    (void)down; (void)got; (void)up; (void)sent;
    return atomic_load(&((Response *)context)->r->cancel);
}
static size_t receive(char *src,size_t stride,size_t count,void *context) {
    Response *sink=context;
    if (!stride || count>(sink->limit-sink->written)/stride || atomic_load(&sink->r->cancel)) return 0;
    size_t n=stride*count;
    long status=0;
    if (curl_easy_getinfo(sink->curl,CURLINFO_RESPONSE_CODE,&status)!=CURLE_OK) return 0;
    if (status!=200) return n;
    if (sink->file) {
        if (fwrite(src,1,n,sink->file)!=n || !digest_add(&sink->digest,src,n)) {
            sink->write_error=true;
            return 0;
        }
        atomic_store(&sink->r->done,sink->written+n);
    } else memcpy(sink->data+sink->written,src,n);
    sink->written+=n;
    return n;
}
static bool cdn(const char *url) {
    static const char *allowed[]={"https://release-assets.githubusercontent.com/","https://objects.githubusercontent.com/"};
    if (!url || strnlen(url,8192)>=8192 || strpbrk(url,"\r\n\t \\#")) return false;
    for (unsigned i=0;i<sizeof allowed/sizeof *allowed;++i)
        if (!strncmp(url,allowed[i],strlen(allowed[i]))) return true;
    return false;
}

// Only the fixed asset URL may redirect, once. Never expose a signed URL in messages.
static const char *request(Response *sink,const char *url) {
    CURL *c=sink->curl=curl_easy_init();
    if (!c) return offline;
    const char *result=offline;
#define SET(opt,val) if (curl_easy_setopt(c,CURLOPT_##opt,val)!=CURLE_OK) goto done
    SET(URL,url);
    SET(USERAGENT,"NX2-BreRun/" IZ_NUP_VERSION);
    SET(SSL_VERIFYPEER,1L);
    SET(SSL_VERIFYHOST,2L);
    SET(FOLLOWLOCATION,0L);
    SET(NOSIGNAL,1L);
    SET(CONNECTTIMEOUT,8L);
    SET(TIMEOUT,sink->file?300L:18L);
    SET(LOW_SPEED_LIMIT,128L);
    SET(LOW_SPEED_TIME,15L);
    SET(XFERINFOFUNCTION,interrupted);
    SET(XFERINFODATA,sink);
    SET(NOPROGRESS,0L);
    SET(MAXFILESIZE_LARGE,(curl_off_t)sink->limit);
    SET(WRITEFUNCTION,receive);
    SET(WRITEDATA,sink);
    for (int attempt=0;attempt<2 && !atomic_load(&sink->r->cancel);++attempt) {
        CURLcode code=curl_easy_perform(c);
        long status=0;
        if (code!=CURLE_OK) {
            if (sink->write_error) result="Cannot finish the download. Check free space on the SD card.";
            else if (code==CURLE_FILESIZE_EXCEEDED || code==CURLE_WRITE_ERROR) result="Release data exceeds the size limit.";
            else if (code==CURLE_OPERATION_TIMEDOUT) result="GitHub timed out. Try again later.";
            else if (code==CURLE_PEER_FAILED_VERIFICATION) result="Could not verify GitHub. Check the system clock.";
            break;
        }
        if (curl_easy_getinfo(c,CURLINFO_RESPONSE_CODE,&status)!=CURLE_OK) break;
        if (status==200) { result=NULL; break; }
        if (status==403 || status==429) { result=limited;break; }
        if (status==404) { result="Release file unavailable. Check again later.";break; }
        char *next=NULL;
        if (!sink->file || attempt || (status!=302 && status!=303 && status!=307) ||
            curl_easy_getinfo(c,CURLINFO_REDIRECT_URL,&next)!=CURLE_OK || !cdn(next)) {
            result="Unexpected response from the release server.";
            break;
        }
        // Keep our own copy before changing options on the handle.
        char target[8192];
        strcpy(target,next);
        SET(URL,target);
    }
#undef SET
done:
    curl_easy_cleanup(c);
    sink->curl=NULL;
    return result;
}

static const char *get_nro(BrReleaseRequest *r,FILE *file) {
    Response sink={.r=r,.file=file,.limit=(size_t)r->offer.bytes};
    char url[192];
    snprintf(url,sizeof url,BR_RELEASE_ROOT "download/v%s/nx2-brerun-v%s.nro",r->offer.version,r->offer.version);
    if (!digest_begin(&sink.digest)) return "Could not start checksum verification.";
    const char *error=request(&sink,url);
    unsigned char sha[32];
    if (error || sink.written!=sink.limit) {
        digest_discard(&sink.digest);
        return error?error:"The download was incomplete. Try again.";
    }
    return digest_end(&sink.digest,sha) && !memcmp(sha,r->offer.sha,32)?NULL:"The NRO did not match the GitHub checksum.";
}

void br_update_online(void *arg) {
    BrReleaseRequest *r=arg;
    const char *error=offline;
    if (!atomic_load(&r->cancel) && curl_global_init(CURL_GLOBAL_DEFAULT)==CURLE_OK) {
        if (r->task==BR_FETCH) error=br_update_remote(r,get_nro);
        else if (r->task==BR_QUERY || r->task==BR_PREVIEW) {
            Response sink={.r=r,.limit=API_LIMIT,.data=malloc(API_LIMIT)};
            error="Not enough memory to check releases.";
            if (sink.data) {
                error=request(&sink,r->task==BR_QUERY?BR_RELEASE_API "/latest":BR_RELEASE_API "?per_page=20");
                if (!error) error=br_release_metadata(r,sink.data,sink.written);
                free(sink.data);
            }
        }
        curl_global_cleanup();
    }
    if (r->task==BR_QUERY && error==limited && !atomic_load(&r->cancel)) {
        // Preserve the lightweight version display if the API quota is exhausted.
        r->offer=(BrUpdate){0};
        br_release_check(r);
        return;
    }
    r->failure=error;
    atomic_store(&r->finished,true);
}
