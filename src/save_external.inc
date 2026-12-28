// SPDX-License-Identifier: GPL-2.0-only
// Foreign sources have no BreRun receipt. Only inspect the two explicit
// subtrees of the selected Title ID in the user's import folder. Neither a
// library path nor an arbitrary filename becomes an import source.
static bool external_source(uint64_t title,bool direct,char path[PATH_SIZE]) {
    if ((title&0xfff) || ((title>>56)!=1 && (title>>56)!=4)) return false;
    char parent[PATH_SIZE];
    snprintf(path,PATH_SIZE,"sdmc:/BreRun/imports/%016" PRIX64 "/%s",title,direct?"save":"lfs-save");
    return return_parent(path,parent) && return_directory(path);
}

// Direct expects one flat tree. Reject profile bundles, tagged exports and
// in-progress metadata here instead of choosing an account for the player.
static bool external_flat(const char *path) {
    uint64_t remaining;
    DIR *dir=iz_open_save_directory(path,&remaining);
    if (!dir) return false;
    bool ok=true;
    while (ok) {
        const struct dirent *e=iz_next_save_entry(dir,&remaining,&ok);
        if (!e) break;
        const char *name=e->d_name;
        if (snapshot_uid(name) || !strcasecmp(name,"BreRun-slot.txt") ||
            !strcasecmp(name,"BreRun-files.tsv") || !strncasecmp(name,".brerun-",8)) ok=false;
    }
    return !closedir(dir) && ok;
}

static bool external_inspect(IzSaveFolder *f,uint64_t block) {
    char source[PATH_SIZE],target[PATH_SIZE];
    if (!block || !external_source(f->title,f->direct,source)) return false;
    if (f->direct)
        return external_flat(source) && direct_measure(f,source,block)==IZ_SAVE_BACKUP_DONE;
    if (!iz_game_slot_path(f->root,f->slot,target,sizeof target)) return false;
    ExportInventory list={0};
    unsigned char *buf=malloc(BUFFER_SIZE);
    bool files=false;
    bool ok=buf && capture_export_inventory(&list,source,target) && exact_save_root(source,&list,0) &&
        folder_measure(f,&list,block,&files) && files && inventory_digest(source,&list,buf,f->digest);
    free_export_inventory(&list);
    free(buf);
    return ok;
}

static bool external_copy(const IzSaveFolder *f,const char *stage,bool verify) {
    char source[PATH_SIZE];
    if (!external_source(f->title,f->direct,source)) return false;
    unsigned char *buf=malloc(2*BUFFER_SIZE);
    bool files=false;
    // Both source layouts contain exactly the files of the destination slot.
    // Check the full tree against the digest captured at review before publish.
    bool ok=buf && snapshot_tree(source,stage,buf,buf+BUFFER_SIZE,MAX_DEPTH,!verify,&files) &&
        files && (!verify || direct_matches(stage,f->digest));
    free(buf);
    return ok;
}
