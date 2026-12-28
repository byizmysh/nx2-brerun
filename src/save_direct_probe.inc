// SPDX-License-Identifier: GPL-2.0-only
static IzSaveBackupResult probe_direct_stamp(IzSaveFolder *f,uint64_t block,bool *same,char latest[20]) {
    char source[PATH_SIZE],root[PATH_SIZE],folder[PATH_SIZE],path[PATH_SIZE],parent[PATH_SIZE];
    bool missing;
    *same=false;
    if (!iz_direct_slot_path(f->root,f->slot,source,sizeof source) ||
        !direct_directory(source,&missing)) return IZ_SAVE_BACKUP_ERROR;
    if (missing) return IZ_SAVE_BACKUP_EMPTY;
    if (!return_parent(source,parent) || !direct_root(f->root,root,&missing)) return IZ_SAVE_BACKUP_ERROR;
    IzSaveBackupResult measured=direct_measure(f,source,block);
    if (measured!=IZ_SAVE_BACKUP_DONE || missing) return measured;
    if (!join(folder,root,strrchr(source,'/')+1) || !direct_directory(folder,&missing))
        return IZ_SAVE_BACKUP_ERROR;
    if (missing) return measured;
    uint64_t remaining;
    DIR *dir=iz_open_save_directory(folder,&remaining);
    if (!dir) return IZ_SAVE_BACKUP_ERROR;
    latest[0]=0;
    bool ok=true;
    while (ok) {
        const struct dirent *entry=iz_next_save_entry(dir,&remaining,&ok);
        if (!entry) break;
        if (direct_stamp(entry->d_name) && strcmp(latest,entry->d_name)<0) strcpy(latest,entry->d_name);
    }
    if (closedir(dir) || !ok) return IZ_SAVE_BACKUP_ERROR;
    if (*latest) {
        if (!join(path,folder,latest) || !return_directory(path)) return IZ_SAVE_BACKUP_ERROR;
        *same=direct_matches(path,f->digest);
    }
    return measured;
}

IzSaveBackupResult iz_direct_probe(IzSaveFolder *f,uint64_t block,bool *same) {
    char latest[20];
    return probe_direct_stamp(f,block,same,latest);
}

IzSaveBackupResult iz_backup_direct_reviewed(const char *self,const IzSaveFolder *f) {
    char data[PATH_SIZE],label[IZ_SAVE_BACKUP_LABEL_SIZE];
    if (!iz_game_data_path(self,f->title,data,sizeof data) || strcmp(data,f->root)) return IZ_SAVE_BACKUP_ERROR;
    return backup_direct_slot(self,f->title,f->slot,f->digest,label);
}
