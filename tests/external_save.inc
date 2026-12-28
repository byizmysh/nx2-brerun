static void external_tests(void) {
#define INPUT "sdmc:/BreRun/imports/0400001234567000"
#define IMPORT_LFS INPUT "/lfs-save"
#define IMPORT_GAME INPUT "/save"
#define DIRECT_COPY DATA "/saves/direct/slot-4"
    assert(!mkdir("sdmc:",0700) && iz_app_data_prepare(APP) && iz_game_layout_prepare(DATA));
    assert(!mkdir("sdmc:/BreRun",0700) && !mkdir("sdmc:/BreRun/imports",0700));
    assert(!mkdir(INPUT,0700) && !mkdir(IMPORT_LFS,0700));
    assert(!mkdir(IMPORT_LFS UID,0700) && !mkdir(IMPORT_LFS "/device",0700));
    put(IMPORT_LFS UID "/one","profile");
    put(IMPORT_LFS "/device/shared","shared");
    game.title+=0x1000;
    assert(folder_job(true)==IZ_SAVE_BACKUP_ERROR);
    game.title-=0x1000;
    put(IMPORT_LFS "/stray","unknown");
    assert(folder_job(true)==IZ_SAVE_BACKUP_ERROR);
    assert(!unlink(IMPORT_LFS "/stray"));
    assert(!symlink("one",IMPORT_LFS UID "/link"));
    assert(folder_job(true)==IZ_SAVE_BACKUP_ERROR);
    assert(!unlink(IMPORT_LFS UID "/link"));
    assert(folder_job(true)==IZ_SAVE_BACKUP_DONE && export.external && !export.direct && export.slot==3);
    assert(export.profiles==1 && export.device && export.bytes==13 && export.count==1);
    put(IMPORT_LFS UID "/one","changed");
    assert(folder_job(false)==IZ_SAVE_BACKUP_ERROR && access(SLOT,F_OK));
    put(IMPORT_LFS UID "/one","profile");
    assert(folder_job(false)==IZ_SAVE_BACKUP_DONE);
    same(SLOT UID "/one","profile");
    same(SLOT "/device/shared","shared");
    char output[512];
    assert(iz_save_history_export(SLOT,game.title,3,output)==IZ_SAVE_BACKUP_DONE);
    assert(!mkdir(IMPORT_GAME,0700));
    put(IMPORT_GAME "/state","game");
    assert(folder_job(true)==IZ_SAVE_BACKUP_DONE && export.count==3 && !export.direct);
    assert(br_folder_import(APP,game,&job,&export,2,true)==IZ_SAVE_BACKUP_DONE && !export.external && export.count==3);
    assert(!mkdir(IMPORT_GAME UID,0700));
    assert(br_folder_import(APP,game,&job,&export,1,true)==IZ_SAVE_BACKUP_ERROR);
    assert(!rmdir(IMPORT_GAME UID));
    assert(br_folder_import(APP,game,&job,&export,1,true)==IZ_SAVE_BACKUP_DONE && export.external &&
           export.direct && export.slot==4 && export.bytes==4 && !export.profiles);
    put(IMPORT_GAME "/state","other");
    assert(folder_job(false)==IZ_SAVE_BACKUP_ERROR && access(DIRECT_COPY,F_OK));
    put(IMPORT_GAME "/state","game");
    assert(!mkdir(DIRECT_COPY,0700));
    put(DIRECT_COPY "/keep","occupied");
    assert(folder_job(false)==IZ_SAVE_BACKUP_ERROR);
    same(DIRECT_COPY "/keep","occupied");
    assert(!unlink(DIRECT_COPY "/keep") && !rmdir(DIRECT_COPY));
    assert(folder_job(false)==IZ_SAVE_BACKUP_DONE);
    same(DIRECT_COPY "/state","game");
    same(IMPORT_GAME "/state","game");
    same(IMPORT_LFS UID "/one","profile");
    assert(iz_game_direct_slot(APP,game.title)==1 && iz_save_history_active_slot(APP,DATA,game)==2);
    puts("PASS external LayeredFS & Direct imports, review, ambiguous profiles, changed sources and exclusive slots");
}
