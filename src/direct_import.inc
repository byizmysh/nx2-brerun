// SPDX-License-Identifier: GPL-2.0-only
// Only live, numbered LayeredFS slots are sources. Build paths from the
// title and validated slot/profile every time, including before publication.
static bool direct_profiles(const char *data,unsigned number,IzDirectBackup items[8],unsigned *count) {
    char slot[PATH_SIZE],path[PATH_SIZE];
    bool missing;
    *count=0;
    if (!join(path,data,"saves") || !direct_directory(path,&missing)) return false;
    if (missing) return true;
    if (!iz_game_slot_path(data,number,slot,sizeof slot) || !direct_directory(slot,&missing)) return false;
    if (missing || iz_save_snapshot_unconfirmed(slot)) return true;
    uint64_t remaining;
    DIR *dir=iz_open_save_directory(slot,&remaining);
    if (!dir) return false;
    bool ok=true,shared=false,skip=false;
    time_t shared_date=0;
    while (ok) {
        const struct dirent *entry=iz_next_save_entry(dir,&remaining,&ok);
        if (!entry) break;
        const char *name=entry->d_name;
        struct stat st;
        uint64_t children;
        if (!snapshot_root(slot,name) || !join(path,slot,name) || lstat(path,&st) ||
            !S_ISDIR(st.st_mode)) { skip=true; break; }
        if (!expected_entry_count(path,&children)) { ok=false; break; }
        if (!children) continue;
        if (!strcmp(name,"device")) {
            shared=true;
            shared_date=st.st_mtime;
            continue;
        }
        if (*count>=8) { skip=true; break; }
        for (unsigned i=0;i<*count;i++) if (!strcasecmp(name,items[i].profile)) skip=true;
        if (skip) break;
        IzDirectBackup *row=items+(*count)++;
        *row=(IzDirectBackup){.slot=number,.folder_time=st.st_mtime};
        memcpy(row->profile,name,33);
    }
    if (closedir(dir) || !ok) return false;
    if (skip) { *count=0; return true; }
    if (shared && !*count) {
        items[0]=(IzDirectBackup){.slot=number,.profile="device",.folder_time=shared_date};
        *count=1;
    }
    for (unsigned i=0;i<*count;i++) {
        IzDirectBackup *row=items+i;
        row->device=shared;
        row->shared_time=shared_date;
        struct tm when;
        if (!gmtime_r(&row->folder_time,&when) ||
            strftime(row->stamp,sizeof row->stamp,"%Y%m%d-%H%M%S-000",&when)!=19) return false;
    }
    return true;
}

static bool direct_import_source(const char *data,const IzDirectBackup *item,char *source,char *device) {
    if (!memchr(item->profile,0,sizeof item->profile) ||
        (!snapshot_uid(item->profile) && strcmp(item->profile,"device"))) return false;
    IzDirectBackup rows[8];
    unsigned count;
    char slot[PATH_SIZE];
    if (!iz_game_slot_path(data,item->slot,slot,sizeof slot) ||
        !direct_profiles(data,item->slot,rows,&count)) return false;
    for (unsigned i=0;i<count;i++) {
        if (strcmp(rows[i].profile,item->profile) || rows[i].device!=item->device ||
            rows[i].folder_time!=item->folder_time || rows[i].shared_time!=item->shared_time) continue;
        *device=0;
        return join(source,slot,item->profile) &&
               (!item->device || !strcmp(item->profile,"device") || join(device,slot,"device"));
    }
    return false;
}

// Direct uses a flat save tree. Account and device data may coexist only
// when their top-level names are disjoint. File creation is exclusive.
// Verify every subtree in both directions and the union at the top level.
static bool direct_copy_verified(const char *source,const char *device,const char *stage,unsigned char *buf) {
    bool copied=false,checked=false;
    if (!buf || !snapshot_tree(source,stage,buf,buf+BUFFER_SIZE,MAX_DEPTH,true,&copied) || !copied) return false;
    if (!*device) return snapshot_tree(source,stage,buf,buf+BUFFER_SIZE,MAX_DEPTH,false,&checked) && checked;
    bool shared=false;
    if (!snapshot_tree(device,stage,buf,buf+BUFFER_SIZE,MAX_DEPTH,true,&shared) || !shared ||
        !snapshot_pass(source,stage,buf,buf+BUFFER_SIZE,MAX_DEPTH,false,&checked,true) || !checked) return false;
    checked=false;
    uint64_t first,second,all;
    return snapshot_pass(device,stage,buf,buf+BUFFER_SIZE,MAX_DEPTH,false,&checked,true) && checked &&
           expected_entry_count(source,&first) && expected_entry_count(device,&second) &&
           expected_entry_count(stage,&all) && first<=all && second==all-first;
}
