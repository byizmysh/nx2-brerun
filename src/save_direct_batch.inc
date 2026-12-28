// SPDX-License-Identifier: GPL-2.0-only
// The Direct loader owns the whole directory, including files at its root.
// Retain the manual backup layout so every batch copy can be restored there.
static IzSaveBackupResult direct_measure(IzSaveFolder *f,const char *path,uint64_t block) {
    ExportInventory list={0};
    unsigned char *buf=malloc(BUFFER_SIZE);
    bool files=false;
    f->bytes=0;
    f->blocks=4; // staged folder, any missing parents and directory growth
    bool ok=buf && block && return_directory(path) && capture_export_inventory(&list,path,NULL);
    for (size_t i=0;ok && i<list.count;i++) {
        const ExportEntry *e=&list.entries[i];
        uint64_t bytes=(uint64_t)e->size, blocks=e->directory ? 1 : bytes/block+(bytes%block!=0);
        if (UINT64_MAX-f->bytes<bytes || UINT64_MAX-f->blocks<blocks) { ok=false; break; }
        f->bytes+=bytes;
        f->blocks+=blocks;
        if (!e->directory) files=true;
    }
    if (ok && files) ok=inventory_digest(path,&list,buf,f->digest);
    free(buf);
    free_export_inventory(&list);
    return !ok ? IZ_SAVE_BACKUP_ERROR : files ? IZ_SAVE_BACKUP_DONE : IZ_SAVE_BACKUP_EMPTY;
}

static bool direct_matches(const char *stage,const char *expected) {
    IzSaveFolder check={0};
    return direct_measure(&check,stage,1)==IZ_SAVE_BACKUP_DONE && !strcmp(check.digest,expected);
}
