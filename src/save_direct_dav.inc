// SPDX-License-Identifier: GPL-2.0-only
// dsav-N-YYYYMMDD-HHMMSSZ-NNN identifies a dated Direct tree. Keep metadata
// outside the payload. Direct games own every filename, including root files.
static bool direct_dav_leaf(const char *leaf) {
    char test[28];
    if (strlen(leaf)!=27 || strncmp(leaf,"dsav-",5)) return false;
    strcpy(test,leaf);
    memcpy(test,"slot",4);
    return folder_leaf(test);
}

static bool direct_dav_path(const IzSaveFolder *f,bool prepare,char path[PATH_SIZE],char parent[PATH_SIZE]) {
    char direct[PATH_SIZE],backups[PATH_SIZE],slot[12],stamp[20],checked[PATH_SIZE];
    if (!direct_dav_leaf(f->leaf) || !return_parent(f->root,checked) || !return_directory(f->root) ||
        !iz_direct_slots_ready(f->root) || !join(backups,f->root,"backups") || !return_directory(backups) ||
        !join(direct,backups,"direct")) return false;
    snprintf(slot,sizeof slot,"slot-%c",f->leaf[5]);
    snprintf(stamp,sizeof stamp,"%.15s-%.3s",f->leaf+7,f->leaf+24);
    if (!join(parent,direct,slot) || !join(path,parent,stamp)) return false;
    if (!prepare) return return_directory(direct) && return_directory(parent) && return_directory(path);
    return (!mkdir(direct,0777) || (errno==EEXIST && return_directory(direct))) &&
           (!mkdir(parent,0777) || (errno==EEXIST && return_directory(parent)));
}

static bool direct_dav_inspect(IzSaveFolder *f,uint64_t block) {
    char path[PATH_SIZE],parent[PATH_SIZE];
    return direct_dav_path(f,false,path,parent) && direct_measure(f,path,block)==IZ_SAVE_BACKUP_DONE;
}

static bool direct_dav_copy(const IzSaveFolder *f,const char *stage,bool verify) {
    char path[PATH_SIZE],parent[PATH_SIZE];
    if (!direct_dav_path(f,false,path,parent)) return false;
    unsigned char *buf=malloc(2*BUFFER_SIZE);
    bool files=false;
    bool ok=buf && snapshot_tree(path,stage,buf,buf+BUFFER_SIZE,MAX_DEPTH,!verify,&files) &&
        files && (!verify || direct_matches(stage,f->digest));
    free(buf);
    return ok;
}
