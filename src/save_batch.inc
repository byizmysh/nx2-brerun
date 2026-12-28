// SPDX-License-Identifier: GPL-2.0-only
// The verified folder itself is the checkpoint. An abandoned .pending tree
// never matches, and a changed live slot always gets a new dated export.
void br_batch_clear(BrBackupBatch *batch) {
    free(batch->items);
    free(batch->titles);
    *batch=(BrBackupBatch){0};
}

static bool batch_ready(BrHomeSave *job) {
    if (atomic_load(&job->stop)) job->error="Stopped. Run the backup again to continue.";
    else if (lfs_in_place() || lfs_language_pending()) job->error="Finish donor recovery first.";
    else return true;
    return false;
}

static int title_order(const void *l,const void *r) {
    uint64_t a=*(const uint64_t *)l,b=*(const uint64_t *)r;
    return (a>b)-(a<b);
}

static bool plan_batch(const char *self,BrHomeSave *job,BrBackupBatch *batch,uint64_t block,uint64_t available) {
    if (batch->items || !batch->titles || !batch->games) return false;
    qsort(batch->titles,batch->games,sizeof *batch->titles,title_order);
    atomic_store(&job->total,batch->games);
    bool enough=true;
    for (size_t i=0;i<batch->games;++i) {
        atomic_store(&job->done,i);
        uint64_t title=batch->titles[i];
        if (i && batch->titles[i-1]==title) continue;
        char roots[IZ_HISTORY_ROOTS][IZ_HISTORY_PATH];
        size_t count;
        if (!batch_ready(job) || !iz_save_history_roots(self,title,(title>>56)==1,roots,&count) || !count)
            return false;
        char data[IZ_HISTORY_PATH];
        if (!iz_game_data_path(self,title,data,sizeof data)) return false;
        for (unsigned id=0;id<18;++id) {
            const bool direct=id>=9;
            const unsigned n=1+id%9;
            if (!batch_ready(job)) return false;
            IzSaveFolder f={.title=title,.slot=n};
            strcpy(f.root,direct ? data : roots[0]);
            bool same;
            IzSaveBackupResult status=(direct ? iz_direct_probe : iz_folder_probe)(&f,block,&same);
            if (status==IZ_SAVE_BACKUP_EMPTY) continue;
            if (status!=IZ_SAVE_BACKUP_DONE) return false;
            if (same) { ++batch->skipped; continue; }
            if (f.bytes>UINT64_MAX-batch->bytes) return false;
            if (f.blocks>available) enough=false;
            else available-=f.blocks;
            if (!(batch->count%16)) {
                if (batch->count>SIZE_MAX/sizeof(BrBackupItem)-16) return false;
                void *rows=realloc(batch->items,(batch->count+16)*sizeof(BrBackupItem));
                if (!rows) return false;
                batch->items=rows;
            }
            BrBackupItem *item=&batch->items[batch->count++];
            item->slot=n;
            item->direct=direct;
            batch->direct+=direct;
            item->title=title;
            strcpy(item->root,f.root);
            strcpy(item->digest,f.digest);
            batch->bytes+=f.bytes;
        }
    }
    if (!enough) job->error="Not enough free space on microSD. No backups started.";
    return enough;
}

static bool write_batch(const char *self,BrHomeSave *job,BrBackupBatch *batch) {
    atomic_store(&job->total,batch->count);
    atomic_store(&job->phase,BR_HOME_COPY);
    for (size_t i=0;i<batch->count;++i) {
        const BrBackupItem *item=batch->items+i;
        char source[IZ_HISTORY_PATH],output[IZ_HISTORY_PATH];
        IzSaveFolder f={.title=item->title,.slot=item->slot};
        strcpy(f.root,item->root);
        struct statvfs space;
        bool same;
        if (!batch_ready(job) || statvfs("sdmc:/",&space) ||
            (item->direct ? iz_direct_probe : iz_folder_probe)(&f,space.f_frsize?space.f_frsize:space.f_bsize,&same)!=IZ_SAVE_BACKUP_DONE ||
            strcmp(f.digest,item->digest) || !batch_ready(job)) return false;
        if (!same) {
            if (f.blocks>space.f_bavail) return false;
            IzSaveBackupResult status;
            if (item->direct) status=iz_backup_direct_reviewed(self,&f);
            else {
                if (!iz_game_slot_path(item->root,item->slot,source,sizeof source)) return false;
                status=iz_save_history_export(source,item->title,item->slot,output);
            }
            if (status==IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED)
                job->error="The last export is visible but the card did not confirm the write. Recheck before continuing.";
            if (status!=IZ_SAVE_BACKUP_DONE) return false;
            if (!item->direct) {
                const char *leaf=strrchr(output,'/');
                if (!leaf || strlen(leaf+1)>=sizeof f.leaf) return false;
                strcpy(f.leaf,leaf+1);
                if (!iz_folder_inspect(&f,space.f_frsize?space.f_frsize:space.f_bsize) ||
                    strcmp(f.digest,item->digest)) return false;
            }
            ++batch->written;
        } else ++batch->skipped;
        atomic_store(&job->done,i+1);
    }
    return true;
}

IzSaveBackupResult br_batch_backup(const char *self,BrHomeSave *job,BrBackupBatch *batch,bool review) {
    job->error="Could not verify all slots. Check the card and retry. Previous exports are safe.";
    if (!iz_save_metadata_begin()) { job->error="Another save operation is in progress."; return IZ_SAVE_BACKUP_ERROR; }
    struct statvfs space;
    bool ok=batch_ready(job) && !statvfs("sdmc:/",&space) &&
        (review ? plan_batch(self,job,batch,space.f_frsize?space.f_frsize:space.f_bsize,space.f_bavail) :
         write_batch(self,job,batch));
    iz_save_metadata_end();
    if (ok) job->error=NULL;
    return !ok ? IZ_SAVE_BACKUP_ERROR : batch->count ? IZ_SAVE_BACKUP_DONE : IZ_SAVE_BACKUP_EMPTY;
}
