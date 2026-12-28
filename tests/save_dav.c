// SPDX-License-Identifier: GPL-2.0-only
#define main audit_main
#include "save_audit_host.c"
#undef main
#include "home_save.h"
#include "save_dav.h"
#include "game_layout.h"
#include "settings.h"

#define APP "sdmc:/switch/nx2-brerun/nx2-brerun.nro"
#define DATA "sdmc:/switch/nx2-brerun/contents/0400001234567000"
#define SOURCE DATA "/saves/slot-6"
#define SLOT DATA "/saves/slot-3"

static bool alter;
size_t __real_fwrite(const void *,size_t,size_t,FILE *);
size_t __wrap_fwrite(const void *src,size_t size,size_t count,FILE *out) {
    if (alter && size==1 && count) {
        alter=false;
        unsigned char first=*(const unsigned char *)src ^ 1;
        return __real_fwrite(&first,1,1,out)+__real_fwrite((const unsigned char *)src+1,1,count-1,out);
    }
    return __real_fwrite(src,size,count,out);
}
static bool recovering;
int lfs_in_place(void) { return recovering; }
bool iz_return_pending(void) { return false; }
const char *lfs_external_recovery_notice(void) { return NULL; }
int lfs_language_pending(void) { return 0; }

int main(int argc,char **argv) {
    assert(argc==2);
    IzSaveHistoryGame game={.title=UINT64_C(0x0400001234567000)};
    BrHomeSave job={0};
    BrSaveDav dav={0};
    IzSaveFolder folder={0};
    char path[512];
    if (!strcmp(argv[1],"init")) {
        assert(iz_app_data_prepare(APP) && iz_game_layout_prepare(DATA));
        assert(!mkdir(SOURCE,0700) && !mkdir(SOURCE "/device",0700));
        put(SOURCE "/device/progress","Original save");
        assert(iz_save_history_export(SOURCE,game.title,6,path)==IZ_SAVE_BACKUP_DONE);
        return 0;
    }
    if (!strcmp(argv[1],"invalid")) {
        assert(!br_dav_endpoint(&dav));
        return 0;
    }
    assert(br_dav_endpoint(&dav));
    dav.self=APP;
    if (!strcmp(argv[1],"disabled")) {
        assert(!dav.automatic && !br_dav_mark_direct(APP,game.title,1) && !br_dav_queue_due(APP));
        return 0;
    }
    if (!strcmp(argv[1],"mark") || !strcmp(argv[1],"mark-s1")) {
        if (!strcmp(argv[1],"mark-s1")) game.title=UINT64_C(0x0100001234567000);
        assert(dav.automatic && br_dav_mark_direct(APP,game.title,game.title>>56==1?0:1) && br_dav_queue_due(APP));
        return 0;
    }
    if (!strncmp(argv[1],"queue",5)) {
        recovering=!strcmp(argv[1],"queue-recover");
        if (!strcmp(argv[1],"queue-cancel")) atomic_store(&job.stop,true);
        if (!strcmp(argv[1],"queue-full")) fail_flush=1;
        if (!strcmp(argv[1],"queue-other")) assert(!br_dav_queue_due(APP));
        const char *message=br_dav_queue(&dav,strcmp(argv[1],"queue-offline")!=0,&job.stop);
        if (message) { puts(message); return 2; }
        assert(!br_dav_queue_due(APP));
        return 0;
    }
    if (!strcmp(argv[1],"direct")) {
        assert(!br_dav_run(&dav,DAV_LIST,game.title,&folder,&job.stop));
        for (dav.index=0;dav.index<dav.count;dav.index++)
            if (!strncmp(dav.names[dav.index]+17,"dsav-",5)) break;
        assert(dav.index<dav.count);
        const char *message=br_dav_run(&dav,DAV_FETCH,game.title,&folder,&job.stop);
        br_dav_clear(&dav);
        if (message) { puts(message); return 2; }
        assert(folder.direct && !folder.external && !job.slot);
        assert(br_folder_import(APP,game,&job,&folder,BR_HOME_NAMED_EXPORT,true)==IZ_SAVE_BACKUP_DONE);
        assert(folder.direct && folder.slot==4 && !job.slot);
        const char *dest=DATA "/saves/direct/slot-4";
        assert(access(dest,F_OK) && !mkdir(dest,0700));
        assert(br_folder_import(APP,game,&job,&folder,0,false)==IZ_SAVE_BACKUP_ERROR && !job.slot);
        assert(!rmdir(dest));
        assert(br_folder_import(APP,game,&job,&folder,0,false)==IZ_SAVE_BACKUP_DONE && job.slot==4);
        assert(iz_game_direct_slot(APP,game.title)==1);
        return 0;
    }
    if (!strcmp(argv[1],"refresh")) {
        assert(!br_dav_run(&dav,DAV_LIST,game.title,&folder,&job.stop));
        assert(dav.count==2 && !strncmp(dav.names[0]+24,"2025",4));
        dav.index=1;
        char chosen[DAV_NAME_SIZE];
        strcpy(chosen,dav.names[dav.index]);
        assert(!strncmp(chosen+24,"2024",4));
        assert(!br_dav_run(&dav,DAV_LIST,game.title,&folder,&job.stop));
        assert(dav.count==3 && dav.index==2 && !strcmp(chosen,dav.names[dav.index]));
        // Truncated XML after valid rows must not replace the last good list.
        assert(br_dav_run(&dav,DAV_LIST,game.title,&folder,&job.stop));
        assert(dav.count==3 && dav.index==2 && !strcmp(chosen,dav.names[dav.index]));
        assert(!br_dav_run(&dav,DAV_LIST,game.title,&folder,&job.stop));
        assert(dav.count==1 && !dav.index && !strncmp(dav.names[0]+24,"2025",4));
        assert(br_dav_run(&dav,DAV_LIST,game.title,&folder,&job.stop));
        assert(!dav.count && !dav.index);
        br_dav_clear(&dav);
        return 0;
    }
    const char *error=NULL;
    if (!strcmp(argv[1],"send") || !strcmp(argv[1],"cancel") || !strcmp(argv[1],"flush") || !strcmp(argv[1],"alter")) {
        assert(br_folder_import(APP,game,&job,&folder,0,true)==IZ_SAVE_BACKUP_DONE);
        if (!strcmp(argv[1],"cancel")) atomic_store(&job.stop,true);
        alter=!strcmp(argv[1],"alter");
        if (!strcmp(argv[1],"flush")) fail_flush=1;
        error=br_dav_run(&dav,DAV_UPLOAD,game.title,&folder,&job.stop);
    } else {
        error=br_dav_run(&dav,DAV_LIST,game.title,&folder,&job.stop);
        if (!error) {
            assert(dav.count==1);
            error=br_dav_run(&dav,DAV_FETCH,game.title,&folder,&job.stop);
        }
        assert(access(SLOT,F_OK) && errno==ENOENT);
        if (!error) {
            assert(br_folder_import(APP,game,&job,&folder,BR_HOME_NAMED_EXPORT,true)==IZ_SAVE_BACKUP_DONE);
            assert(folder.slot==3 && !job.slot && access(SLOT,F_OK));
            if (!strcmp(argv[1],"confirm")) {
                assert(!mkdir(SLOT,0700));
                put(SLOT "/preserve","other");
                assert(br_folder_import(APP,game,&job,&folder,0,false)==IZ_SAVE_BACKUP_ERROR && !job.slot);
                assert(!unlink(SLOT "/preserve") && !rmdir(SLOT));
                assert(br_folder_import(APP,game,&job,&folder,0,false)==IZ_SAVE_BACKUP_DONE && job.slot==3);
            }
        }
    }
    br_dav_clear(&dav);
    if (error) puts(error);
    return error ? 2 : 0;
}
