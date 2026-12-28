// SPDX-License-Identifier: GPL-2.0-only
// Read-only diagnostics. Never load a plugin or use a manifest path outside kaihen/lib.
#include "kaihen_status.h"
#include "checked_file_io.h"
#include <ctype.h>
#include <json-c/json.h>
#include <strings.h>

#define HEN_ROOT "sdmc:/kaihen/"
#define LIB_PREFIX "kaihen/lib/"
#define PLUGINS HEN_ROOT "plugins"

static bool cancelled(void *context) {
    return atomic_load(&((BrHenRequest *)context)->cancel);
}

static json_object *read_json(const char *path, size_t limit) {
    struct stat st;
    if (lstat(path,&st) || !S_ISREG(st.st_mode) || st.st_size<2 || (uint64_t)st.st_size>limit) return NULL;
    FILE *file=fopen(path,"rb");
    if (!file) return NULL;
    const size_t size=(size_t)st.st_size;
    char *data=malloc(size);
    bool ok=data && fread(data,1,size,file)==size && !memchr(data,0,size) && fgetc(file)==EOF && !ferror(file);
    if (fclose(file)) ok=false;
    json_object *obj=NULL;
    json_tokener *parser=ok?json_tokener_new_ex(12):NULL;
    if (parser) {
        json_tokener_set_flags(parser,JSON_TOKENER_STRICT|JSON_TOKENER_VALIDATE_UTF8);
        obj=json_tokener_parse_ex(parser,data,(int)size);
        if (json_tokener_get_error(parser)!=json_tokener_success || json_tokener_get_parse_end(parser)!=size ||
            !json_object_is_type(obj,json_type_object)) {
            json_object_put(obj);
            obj=NULL;
        }
        json_tokener_free(parser);
    }
    free(data);
    return obj;
}

static json_object *field(json_object *obj,const char *key,enum json_type type) {
    json_object *v=NULL;
    return json_object_is_type(obj,json_type_object) && json_object_object_get_ex(obj,key,&v) &&
        json_object_is_type(v,type)?v:NULL;
}

static const char *string_field(json_object *obj,const char *key) {
    json_object *v=field(obj,key,json_type_string);
    const char *s=v?json_object_get_string(v):NULL;
    if (!s || strlen(s)!=(size_t)json_object_get_string_len(v)) return "";
    for (const unsigned char *p=(const unsigned char *)s; *p; ++p)
        if (*p<32 || *p==127) return "";
    return s;
}

static bool parse_library(json_object *file,BrHenReport *r) {
    const char *path=string_field(file,"path"), *digest=string_field(file,"sha256");
    json_object *size=field(file,"size",json_type_int);
    if (!size || json_object_get_int64(size)<=0 || json_object_get_int64(size)>512*1024*1024 ||
        strlen(digest)!=64 || strncmp(path,LIB_PREFIX,sizeof LIB_PREFIX-1) || r->libraries>=BR_HEN_LIBS) return false;
    const char *name=path+sizeof LIB_PREFIX-1;
    if (strncmp(name,"lib",3) || !strstr(name,".so") || strlen(name)>=sizeof r->lib[0].name ||
        strspn(name,"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_+.-")!=strlen(name)) return false;
    for (unsigned i=0;i<r->libraries;++i)
        if (!strcasecmp(r->lib[i].name,name)) return false;
    BrHenLibrary *lib=r->lib+r->libraries;
    strcpy(lib->name,name);
    lib->bytes=(uint64_t)json_object_get_int64(size);
    for (unsigned i=0;i<32;++i) {
        const unsigned char a=digest[2*i], b=digest[2*i+1];
        if (!isxdigit(a) || !isxdigit(b)) return false;
        lib->hash[i]=(unsigned char)((isdigit(a)?a-'0':tolower(a)-'a'+10)*16+(isdigit(b)?b-'0':tolower(b)-'a'+10));
    }
    ++r->libraries;
    return true;
}

static bool parse_manifest(json_object *root,BrHenReport *r) {
    const char *version=string_field(root,"version");
    json_object *groups=field(root,"components",json_type_array);
    if (!*version || strlen(version)>=sizeof r->version || !groups) return false;
    strcpy(r->version,version);
    size_t used=0;
    for (size_t i=0;i<json_object_array_length(groups);++i) {
        json_object *group=json_object_array_get_idx(groups,i);
        const char *name=string_field(group,"name"), *ver=string_field(group,"version");
        json_object *files=field(group,"files",json_type_array);
        if (!*name || !*ver || !files || !json_object_array_length(files)) return false;
        int n=snprintf(r->components+used,sizeof r->components-used,"%s%s %s",i?"    ·    ":"",name,ver);
        if (n<0 || (size_t)n>=sizeof r->components-used) return false;
        used+=(size_t)n;
        for (size_t j=0;j<json_object_array_length(files);++j)
            if (!parse_library(json_object_array_get_idx(files,j),r)) return false;
    }
    return r->libraries!=0;
}

static BrHenCheck verify_library(BrHenRequest *req,const BrHenLibrary *lib) {
    char path[160];
    snprintf(path,sizeof path,HEN_ROOT "lib/%s",lib->name);
    struct stat st;
    if (lstat(path,&st)) return errno==ENOENT?BR_HEN_MISSING:BR_HEN_IO;
    if (!S_ISREG(st.st_mode)) return BR_HEN_IO;
    if (st.st_size<0 || (uint64_t)st.st_size!=lib->bytes) return BR_HEN_SIZE;
    unsigned char hash[32];
    if (!hash_file_interruptible(path,lib->bytes,hash,cancelled,req)) return BR_HEN_IO;
    return memcmp(hash,lib->hash,sizeof hash)?BR_HEN_DIGEST:BR_HEN_OK;
}

static void plugin_settings(BrHenPlugin *entry) {
    char path[240];
    snprintf(path,sizeof path,PLUGINS "/%s/toolbox.json",entry->name);
    struct stat st;
    if (lstat(path,&st) && errno==ENOENT) {
        strcpy(entry->settings,"No toolbox.json");
        return;
    }
    json_object *obj=read_json(path,16384);
    json_object *start=field(obj,"auto_start",json_type_boolean);
    json_object *reboot=field(obj,"requires_reboot",json_type_boolean);
    json_object *order=field(obj,"load_priority",json_type_int);
    if (!obj || (!start && json_object_object_get_ex(obj,"auto_start",NULL)) ||
        (!reboot && json_object_object_get_ex(obj,"requires_reboot",NULL)) ||
        (!order && json_object_object_get_ex(obj,"load_priority",NULL))) {
        strcpy(entry->settings,"Check toolbox.json");
    } else {
        char priority[32]="";
        if (order) snprintf(priority,sizeof priority,"   ·   Priority %d",json_object_get_int(order));
        snprintf(entry->settings,sizeof entry->settings,"%s%s%s",
            !start?"Auto-start unspecified":json_object_get_boolean(start)?"Auto-start on":"Auto-start off",
            reboot && json_object_get_boolean(reboot)?"   ·   Restart required":"",priority);
    }
    json_object_put(obj);
}

static int by_name(const void *a,const void *b) {
    return strcasecmp(((const BrHenPlugin *)a)->name,((const BrHenPlugin *)b)->name);
}

static void read_plugins(BrHenRequest *req) {
    BrHenReport *r=&req->report;
    DIR *dir=opendir(PLUGINS);
    if (!dir) {
        if (errno!=ENOENT) r->plugin_notice="Cannot open plugins folder";
        return;
    }
    while (!cancelled(req)) {
        errno=0;
        const struct dirent *e=readdir(dir);
        if (!e) {
            if (errno) r->plugin_notice="Incomplete folder listing";
            break;
        }
        const char *name=e->d_name;
        if (name[0]=='.') continue;
        if (strlen(name)>=sizeof r->plugin[0].name || strpbrk(name,"/:\\\r\n\t")) {
            r->plugin_notice="Some names skipped";
            continue;
        }
        char path[384];
        struct stat st;
        snprintf(path,sizeof path,PLUGINS "/%s",name);
        if (lstat(path,&st)) { r->plugin_notice="Incomplete folder listing"; continue; }
        bool folder=S_ISDIR(st.st_mode);
        if (folder) {
            snprintf(path,sizeof path,PLUGINS "/%s/%s.nso",name,name);
            if (lstat(path,&st) || !S_ISREG(st.st_mode)) {
                r->plugin_notice="Some plugin folders incomplete";
                continue;
            }
        } else if (!S_ISREG(st.st_mode) || strlen(name)<=4 || strcasecmp(name+strlen(name)-4,".nso")) continue;
        if (r->plugins==BR_HEN_PLUGINS) { r->plugin_notice="First 64 plugins shown"; break; }
        BrHenPlugin *entry=r->plugin+r->plugins++;
        strcpy(entry->name,name);
        if (folder) plugin_settings(entry);
        else strcpy(entry->settings,"Legacy NSO outside a plugin folder");
    }
    closedir(dir);
    qsort(r->plugin,r->plugins,sizeof r->plugin[0],by_name);
}

void br_hen_read(void *context) {
    BrHenRequest *req=context;
    BrHenReport *r=&req->report;
    memset(r,0,sizeof *r);
    // Observe a private copy of the session grant. This check cannot grant access.
    r->live=iz_path_observe(&req->grant);
    json_object *root=read_json(HEN_ROOT "system.json",65536);
    if (!root || !parse_manifest(root,r)) {
        r->manifest_error=root?"Invalid library list in system.json":"Cannot read kaihen/system.json";
        r->libraries=0;
        r->components[0]=r->version[0]=0;
    }
    json_object_put(root);
    if (!cancelled(req)) read_plugins(req);
    if (req->verify && !r->manifest_error) {
        for (unsigned i=0;i<r->libraries && !cancelled(req);++i) {
            BrHenLibrary *lib=r->lib+i;
            lib->check=verify_library(req,lib);
            if (lib->check==BR_HEN_OK) ++r->matches;
            atomic_store(&req->completed,i+1);
        }
        r->checked=!cancelled(req);
    }
    atomic_store_explicit(&req->done,true,memory_order_release);
}
