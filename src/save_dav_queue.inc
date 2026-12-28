// SPDX-License-Identifier: GPL-2.0-only
// Empty directories are atomic work records. The only payload we ever queue
// is a verified, dated Direct backup. No recorded string becomes an SD path.
#include "layered/upstream/lfs_run.h"
#include "layered/file_return.h"

typedef struct {
    char checks[PATH_SIZE],pending[PATH_SIZE],sent[PATH_SIZE];
} DavQueue;

static bool dav_queue_safe(const atomic_bool *stop) {
    return !atomic_load(stop) && !lfs_external_recovery_notice() && !lfs_in_place() &&
        !lfs_language_pending() && !iz_return_pending();
}

static bool dav_queue_paths(const char *self,const DavConfig *cfg,DavQueue *q,bool create) {
    if (!cfg->automatic) return false;
    // Changing server or account never redirects previously queued data.
    Digest id={0};
    unsigned char bytes[32];
    if (!digest_begin(&id) || !digest_add(&id,cfg->url,strlen(cfg->url)+1) ||
        !digest_add(&id,cfg->user,strlen(cfg->user)) || !digest_end(&id,bytes)) {
        digest_discard(&id);
        return false;
    }
    char name[80]="webdav-",root[PATH_SIZE],parent[PATH_SIZE];
    for (unsigned i=0;i<32;i++) snprintf(name+7+i*2,3,"%02x",bytes[i]);
    if (!iz_app_data_path(self,name,root,sizeof root) || !return_parent(root,parent) ||
        !join(q->checks,root,"check") || !join(q->pending,root,"pending") || !join(q->sent,root,"sent"))
        return false;
    if (!create) return return_directory(root) && return_directory(q->checks) &&
        return_directory(q->pending) && return_directory(q->sent);
    if (!ensure_save_folder(root) || !ensure_save_folder(q->checks) || !ensure_save_folder(q->pending) ||
        !ensure_save_folder(q->sent)) return false;
#ifdef __SWITCH__
    // The subsequent marker commit covers the entire SD device.
    return true;
#else
    return sync_save_directory(root) && sync_save_directory(parent);
#endif
}

static bool dav_queue_title(uint64_t title) {
    return !(title&0xfff) && ((title>>56)==1 || (title>>56)==4);
}

// Called once by the Direct loader with the resolved slot. No reads of game
// data and no networking in the game process. A later library visit consumes it.
bool br_dav_mark_direct(const char *self,uint64_t title,unsigned slot) {
    DavConfig cfg={0};
    DavQueue q;
    bool ready=dav_queue_title(title) && dav_config(&cfg) && cfg.automatic;
    // The standalone Switch 1 engine resolves the same title preference.
    if (ready && !slot && title>>56==1) slot=iz_game_direct_slot(self,title);
    ready=ready && slot>=1 && slot<=9 && dav_queue_paths(self,&cfg,&q,true);
    dav_wipe(&cfg,sizeof cfg);
    if (!ready) return false;
    char name[24],marker[PATH_SIZE];
    snprintf(name,sizeof name,"%016" PRIX64 "-%u",title,slot);
    return join(marker,q.checks,name) && ensure_save_folder(marker) && sync_save_directory(q.checks);
}

bool br_dav_queue_due(const char *self) {
    DavConfig cfg={0};
    DavQueue q;
    uint64_t count;
    bool due=dav_config(&cfg) && dav_queue_paths(self,&cfg,&q,false) &&
        ((expected_entry_count(q.checks,&count) && count) || (expected_entry_count(q.pending,&count) && count));
    dav_wipe(&cfg,sizeof cfg);
    return due;
}

typedef struct { char name[110]; uint64_t title; } DavRecord;

// Take a complete snapshot before adding or retiring any markers.
static DavRecord *dav_records(const char *parent,bool pending,size_t *count) {
    *count=0;
    uint64_t left;
    DIR *dir=iz_open_save_directory(parent,&left);
    if (!dir) return NULL;
    DavRecord *records=left<=4096 ? calloc(left+1,sizeof *records) : NULL;
    bool ok=records!=NULL;
    while (ok) {
        const struct dirent *entry=iz_next_save_entry(dir,&left,&ok);
        if (!entry) break;
        const char *name=entry->d_name;
        char child[PATH_SIZE],leaf[28];
        if (strlen(name)!=(pending?109:18) || strspn(name,"0123456789ABCDEF")!=16 ||
            name[16]!='-' || !join(child,parent,name) || !return_directory(child)) { ok=false; break; }
        uint64_t title=strtoull(name,NULL,16);
        if (!dav_queue_title(title)) { ok=false; break; }
        if (pending) {
            memcpy(leaf,name+17,27);
            leaf[27]=0;
            if (!direct_dav_leaf(leaf) || name[44]!='-' || strspn(name+45,"0123456789abcdef")!=64)
                { ok=false; break; }
        } else if (name[17]<'1' || name[17]>'9') { ok=false; break; }
        DavRecord *record=records+(*count)++;
        record->title=title;
        strcpy(record->name,name);
    }
    if (closedir(dir) || !ok) { free(records); return NULL; }
    return records;
}

static bool dav_stage_check(const char *self,const DavQueue *q,const DavRecord *record,const atomic_bool *stop) {
    IzSaveFolder f={.title=record->title,.slot=(unsigned)(record->name[17]-'0'),.direct=true};
    char check[PATH_SIZE],stamp[20];
    if (!iz_game_data_path(self,f.title,f.root,sizeof f.root) || !join(check,q->checks,record->name)) return false;
    bool same;
    IzSaveBackupResult result=probe_direct_stamp(&f,1,&same,stamp);
    if (result==IZ_SAVE_BACKUP_DONE) {
        if (!same) {
            char label[IZ_SAVE_BACKUP_LABEL_SIZE];
            if (!dav_queue_safe(stop) ||
                backup_direct_slot(self,f.title,f.slot,f.digest,label)!=IZ_SAVE_BACKUP_DONE) return false;
            const char *last=strrchr(label,'/');
            if (!last || !direct_stamp(last+1)) return false;
            strcpy(stamp,last+1);
        }
        char name[110],pending[PATH_SIZE],sent[PATH_SIZE];
        int n=snprintf(name,sizeof name,"%016" PRIX64 "-dsav-%u-%.15sZ-%.3s-%s",
                       f.title,f.slot,stamp,stamp+16,f.digest);
        if (n!=109 || !join(pending,q->pending,name) || !join(sent,q->sent,name)) return false;
        struct stat st;
        if (lstat(sent,&st)) {
            if (errno!=ENOENT || !ensure_save_folder(pending) || !sync_save_directory(q->pending)) return false;
        } else if (!S_ISDIR(st.st_mode)) return false;
    } else if (result!=IZ_SAVE_BACKUP_EMPTY) return false;
    return !rmdir(check) && sync_save_directory(q->checks);
}

static const char *dav_send_record(BrSaveDav *dav,const DavQueue *q,const DavRecord *record,
                                    const atomic_bool *stop) {
    IzSaveFolder f={.title=record->title,.direct=true};
    memcpy(f.leaf,record->name+17,27);
    strcpy(f.digest,record->name+45);
    char stage[PATH_SIZE],path[PATH_SIZE],pending[PATH_SIZE],sent[PATH_SIZE];
    if (!iz_game_data_path(dav->self,f.title,f.root,sizeof f.root) ||
        !join(pending,q->pending,record->name) || !join(sent,q->sent,record->name)) return dav_space;
    DavConfig cfg={0};
    DavQueue current;
    const char *error="Direct WebDAV paused. Check the settings and recovery status.";
    if (dav_config(&cfg) && dav_queue_paths(dav->self,&cfg,&current,false) &&
        !strcmp(current.pending,q->pending) && dav_queue_safe(stop)) {
        error=dav_space;
        if (create_staging_directory(stage,DAV_BASE,".dav-")) {
            atomic_store(&dav->phase,0);
            if (join(path,stage,"backup.zip")) error=dav_send(dav,&cfg,path,&f,stop);
            if (!clear_save_stage(stage)) error=dav_space;
        }
    }
    dav_wipe(&cfg,sizeof cfg);
    if (error) return error;
    if (!publish_new_directory(pending,sent) || !sync_save_directory(q->sent) ||
        !sync_save_directory(q->pending)) return dav_space;
    return NULL;
}

static const char *dav_queue_locked(BrSaveDav *dav,bool online,const atomic_bool *stop) {
    DavConfig cfg={0};
    DavQueue q;
    bool ready=dav_config(&cfg) && dav_queue_paths(dav->self,&cfg,&q,false) &&
        (!dav->endpoint[0] || !strcmp(dav->endpoint,cfg.url));
    dav_wipe(&cfg,sizeof cfg);
    if (!ready) return "No Direct queue for this WebDAV account.";
    size_t count;
    DavRecord *records=dav_records(q.checks,false,&count);
    if (!records) return dav_space;
    const char *error=NULL;
    // Do all local work before contacting the server, even if Wi-Fi is down.
    for (size_t i=0;i<count;i++) {
        if (!dav_queue_safe(stop)) { free(records); return "Direct backup paused. Retry after recovery."; }
        if (!dav_stage_check(dav->self,&q,records+i,stop)) error=dav_space;
    }
    free(records);
    records=dav_records(q.pending,true,&count);
    if (!records) return dav_space;
    if (count) {
        if (!online || curl_global_init(CURL_GLOBAL_DEFAULT)!=CURLE_OK) error=dav_failure;
        else {
            for (size_t i=0;i<count && !atomic_load(stop);i++) {
                const char *problem=dav_send_record(dav,&q,records+i,stop);
                if (problem) {
                    error=problem;
                    if (problem==dav_failure) break;
                }
            }
            curl_global_cleanup();
        }
    }
    free(records);
    return error;
}

const char *br_dav_queue(BrSaveDav *dav,bool online,const atomic_bool *stop) {
    if (!dav_queue_safe(stop)) return "Direct backup paused. Retry after recovery.";
    if (!iz_save_metadata_begin()) return "Another save operation is in progress.";
    const char *error=dav_queue_locked(dav,online,stop);
    iz_save_metadata_end();
    return atomic_load(stop) ? "Direct queue paused. Local backups kept." : error;
}
