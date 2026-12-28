// Keep this fixture alongside HOME so both imports exercise the same publication code.
static IzSaveFolder export;
static IzSaveBackupResult folder_job(bool review) {
    atomic_store(&job.stop,false);
    atomic_store(&job.phase,BR_HOME_LOOKUP);
    return br_folder_import(APP,game,&job,&export,0,review);
}

static void folder_tests(bool interrupt,bool resume) {
#define SOURCE DATA "/saves/slot-6"
#define OTHER "/0000000000000054000000000000002b"
    if (!resume) {
        assert(!mkdir("sdmc:",0700) && iz_app_data_prepare(APP) && iz_game_layout_prepare(DATA));
        assert(!mkdir(SOURCE,0700) && !mkdir(SOURCE UID,0700) && !mkdir(SOURCE OTHER,0700));
        assert(!mkdir(SOURCE "/device",0700) && !mkdir(SOURCE UID "/empty",0700));
        put(SOURCE UID "/one","first");
        put(SOURCE OTHER "/two","second");
        put(SOURCE "/device/shared","all");
        assert(folder_job(true)==IZ_SAVE_BACKUP_ERROR);
        char output[512];
        assert(iz_save_history_export(SOURCE,game.title,6,output)==IZ_SAVE_BACKUP_DONE);
        assert(iz_save_history_export(SOURCE,game.title,6,output)==IZ_SAVE_BACKUP_DONE);
    }
    assert(folder_job(true)==IZ_SAVE_BACKUP_DONE && !job.slot && export.slot==3 && export.count==2);
    assert(export.device && export.profiles==2 && export.bytes==14);
    char file[768], receipt[768], root[512];
    snprintf(root,sizeof root,"sdmc:/BreRun/exports/0400001234567000/%s",export.leaf);
    snprintf(file,sizeof file,"%s" UID "/one",root);
    snprintf(receipt,sizeof receipt,"%s/BreRun-slot.txt",root);
    if (!resume) {
        game.title+=0x1000;
        assert(folder_job(false)==IZ_SAVE_BACKUP_ERROR);
        assert(!mkdir("sdmc:/BreRun/exports/0400001234568000",0700));
        char wrong[512];
        snprintf(wrong,sizeof wrong,"sdmc:/BreRun/exports/0400001234568000/%s",export.leaf);
        assert(!rename(root,wrong));
        assert(folder_job(true)==IZ_SAVE_BACKUP_ERROR);
        assert(!rename(wrong,root));
        game.title-=0x1000;
        assert(folder_job(true)==IZ_SAVE_BACKUP_DONE && !job.slot);
        put(file,"wrong");
        assert(folder_job(false)==IZ_SAVE_BACKUP_ERROR && access(SLOT,F_OK));
        put(file,"first");
        assert(!rename(file,"original") && !symlink(SOURCE UID "/one",file));
        assert(folder_job(false)==IZ_SAVE_BACKUP_ERROR && access(SLOT,F_OK));
        assert(!unlink(file) && !rename("original",file));
        out_of_space=true;
        assert(folder_job(false)==IZ_SAVE_BACKUP_ERROR && access(SLOT,F_OK));
        out_of_space=false;
        recovery=true;
        assert(folder_job(false)==IZ_SAVE_BACKUP_ERROR && access(SLOT,F_OK));
        recovery=false;
        fail_flush=1;
        assert(folder_job(false)==IZ_SAVE_BACKUP_ERROR && access(SLOT,F_OK));
        fail_flush=0;
        assert(!mkdir(SLOT,0700));
        put(SLOT "/keep","occupied");
        assert(folder_job(false)==IZ_SAVE_BACKUP_ERROR);
        same(SLOT "/keep","occupied");
        assert(!unlink(SLOT "/keep") && !rmdir(SLOT));
        folder_race=true;
        assert(folder_job(false)==IZ_SAVE_BACKUP_ERROR && !folder_race && !job.slot);
        same(SLOT "/keep","other writer");
        assert(!unlink(SLOT "/keep") && !rmdir(SLOT));
        if (interrupt) {
            interrupted=true;
            folder_job(false);
            assert(false);
        }
    }
    assert(folder_job(false)==IZ_SAVE_BACKUP_DONE && job.slot==3);
    same(SLOT UID "/one","first");
    same(SLOT OTHER "/two","second");
    same(SLOT "/device/shared","all");
    assert(!access(SLOT UID "/empty",F_OK));
    assert(access(SLOT "/BreRun-slot.txt",F_OK) && access(SLOT "/BreRun-files.tsv",F_OK));
    assert(!access(receipt,F_OK));
    same(file,"first");
    same(SOURCE UID "/one","first");
    assert(iz_save_history_active_slot(APP,DATA,game)==2);
    for (unsigned i=4;i<=9;++i) {
        char path[512];
        if (i!=6) assert(iz_game_slot_path(DATA,i,path,sizeof path) && !mkdir(path,0700));
    }
    assert(folder_job(true)==IZ_SAVE_BACKUP_DONE && !job.slot && !export.slot);
    assert(folder_job(false)==IZ_SAVE_BACKUP_ERROR && !job.slot);
    same(file,"first");
    game=(IzSaveHistoryGame){.switch1=true,.title=donor};
    const char *s1=KAI "/contents/0100001234567000";
    IzLayeredSettings cfg={.slot=2,.slot_selected=true};
    assert(iz_game_layout_prepare(s1) && iz_layered_settings_write(s1,&cfg));
    char output[512];
    assert(iz_save_history_export("missing",game.title,2,output)==IZ_SAVE_BACKUP_ERROR);
    assert(!mkdir(KAI "/contents/0100001234567000/saves/slot-2",0700));
    assert(!mkdir(KAI "/contents/0100001234567000/saves/slot-2" UID,0700));
    put(KAI "/contents/0100001234567000/saves/slot-2" UID "/s1","start");
    assert(iz_save_history_export(KAI "/contents/0100001234567000/saves/slot-2",game.title,2,output)==IZ_SAVE_BACKUP_DONE);
    assert(folder_job(true)==IZ_SAVE_BACKUP_DONE && export.profiles==1 && !export.device);
    assert(folder_job(false)==IZ_SAVE_BACKUP_DONE && job.slot==3);
    same(KAI "/contents/0100001234567000/saves/slot-3" UID "/s1","start");
    puts("PASS SD export import: title, SHA-256, ownership, space, occupied/full slots, shared data and source preservation");
}
