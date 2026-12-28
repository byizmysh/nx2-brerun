static BrBackupBatch batch;
static IzSaveBackupResult bulk(bool review) {
    atomic_store(&job.stop,false);
    atomic_store(&job.total,0);
    atomic_store(&job.done,0);
    atomic_store(&job.phase,BR_HOME_LOOKUP);
    if (review) {
        br_batch_clear(&batch);
        batch.titles=calloc(2,sizeof(uint64_t));
        assert(batch.titles);
        batch.games=2;
        batch.titles[0]=batch.titles[1]=game.title;
    }
    return br_batch_backup(APP,&job,&batch,review);
}

static void batch_tests(void) {
#define FIRST DATA "/saves/slot-1"
#define SECOND DATA "/saves/slot-2"
    assert(!mkdir("sdmc:",0700) && iz_app_data_prepare(APP) && iz_game_layout_prepare(DATA));
    assert(!mkdir(FIRST,0700) && !mkdir(FIRST UID,0700));
    assert(!mkdir(SECOND,0700) && !mkdir(SECOND "/device",0700));
    put(FIRST UID "/one","first");
    put(SECOND "/device/two","second");
    recovery=true;
    assert(bulk(true)==IZ_SAVE_BACKUP_ERROR);
    recovery=false;
    out_of_space=true;
    assert(bulk(true)==IZ_SAVE_BACKUP_ERROR);
    out_of_space=false;
    assert(bulk(true)==IZ_SAVE_BACKUP_DONE && batch.count==2 && batch.bytes==11);
    assert(access("sdmc:/BreRun/exports",F_OK));
    put(FIRST UID "/one","edits");
    assert(bulk(false)==IZ_SAVE_BACKUP_ERROR && !batch.written);
    put(FIRST UID "/one","first");
    stop_batch=true;
    assert(bulk(false)==IZ_SAVE_BACKUP_ERROR && batch.written==1);
    stop_batch=false;
    assert(bulk(true)==IZ_SAVE_BACKUP_DONE && batch.count==1 && batch.skipped==1 && batch.bytes==6);
    assert(bulk(false)==IZ_SAVE_BACKUP_DONE && batch.written==1);
    assert(bulk(true)==IZ_SAVE_BACKUP_EMPTY && batch.skipped==2);
    assert(folder_job(true)==IZ_SAVE_BACKUP_DONE && export.count==2 && export.slot==3);
    assert(folder_job(false)==IZ_SAVE_BACKUP_DONE && job.slot==3);
    same(SLOT "/device/two","second");
    char saved[512];
    snprintf(saved,sizeof saved,"sdmc:/BreRun/exports/0400001234567000/%s/device/two",export.leaf);
    put(saved,"damage");
    assert(bulk(true)==IZ_SAVE_BACKUP_DONE && batch.count==2 && batch.skipped==1);
    assert(bulk(false)==IZ_SAVE_BACKUP_DONE && batch.written==2);
    same(saved,"damage");
    same(FIRST UID "/one","first");
    same(SECOND "/device/two","second");
    // Direct owns root files as well as device data. Neither can be
    // filtered using the LayeredFS profile directory rules.
#define D1 DATA "/saves/direct/slot-1"
#define D9 DATA "/saves/direct/slot-9"
    assert(!mkdir(D1,0700) && !mkdir(D1 "/device",0700) && !mkdir(D9,0700));
    put(D1 "/main","flat");
    put(D1 "/device/shared","all");
    put(D9 "/last","nine");
    assert(bulk(true)==IZ_SAVE_BACKUP_DONE && batch.direct==2 && batch.count==2 &&
           batch.skipped==3 && batch.bytes==11);
    put(D1 "/main","edit");
    assert(bulk(false)==IZ_SAVE_BACKUP_ERROR && !batch.written);
    put(D1 "/main","flat");
    assert(bulk(true)==IZ_SAVE_BACKUP_DONE);
    assert(bulk(false)==IZ_SAVE_BACKUP_DONE && batch.written==2);
    assert(bulk(true)==IZ_SAVE_BACKUP_EMPTY && batch.skipped==5);
    IzDirectBackups copies={0};
    assert(iz_direct_list(APP,game.title,&copies)==IZ_SAVE_BACKUP_DONE && copies.count==2);
    const IzDirectBackup *one=&copies.items[copies.items[0].slot!=1];
    assert(one->slot==1 && iz_direct_restore(APP,game.title,one,4)==IZ_SAVE_BACKUP_DONE);
    same(DATA "/saves/direct/slot-4/main","flat");
    same(DATA "/saves/direct/slot-4/device/shared","all");
    same(FIRST UID "/one","first");
    snprintf(saved,sizeof saved,DATA "/backups/direct/slot-1/%s/main",one->stamp);
    put(saved,"bad");
    assert(bulk(true)==IZ_SAVE_BACKUP_DONE && batch.count==2 && batch.direct==2);
    assert(bulk(false)==IZ_SAVE_BACKUP_DONE && batch.written==2);
    same(saved,"bad");
    same(D1 "/main","flat");
    same(D9 "/last","nine");
    assert(!symlink("main",D1 "/alias"));
    assert(bulk(true)==IZ_SAVE_BACKUP_ERROR);
    free(copies.items);
    br_batch_clear(&batch);
    puts("PASS batch review, interruption, verified resume, restore and detection of damaged exports");
}
