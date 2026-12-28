// SPDX-License-Identifier: GPL-2.0-only
// Called on the save worker. Download only publishes an SD export and reviews
// it. The ordinary A confirmation rechecks the free slot before any copy.
static void home_dav_run(void) {
    IzSaveFolder selected=home_ui.folder;
    home_ui.dav.self=home_ui.default_app ? NULL : home_ui.self;
    home_ui.dav_note=home_ui.dav_action==DAV_QUEUE ?
        br_dav_queue(&home_ui.dav,home_ui.dav_online,&home_ui.job.stop) :
        br_dav_run(&home_ui.dav,home_ui.dav_action,home_ui.game.title,&selected,&home_ui.job.stop);
    if (!home_ui.dav_note && home_ui.dav_action==DAV_FETCH) {
        if (br_folder_import(home_ui.default_app ? NULL : home_ui.self,home_ui.game,
                &home_ui.job,&selected,BR_HOME_NAMED_EXPORT,true)==IZ_SAVE_BACKUP_DONE)
            home_ui.folder=selected;
        else home_ui.dav_note="Export on SD. Reopen Import save to check the destination.";
    }
    atomic_store(&home_ui.finished,true);
}

static void home_dav_finish(void) {
    if (home_ui.dav_online) iz_network_release();
    home_ui.dav_online=false;
    home_ui.screen=HOME_DAV;
    if (!home_ui.dav_note && home_ui.dav_action==DAV_QUEUE)
        home_ui.dav_note="Direct queue complete. Local backups kept.";
    if (!home_ui.dav_note && home_ui.dav_action==DAV_UPLOAD)
        home_ui.dav_note="Backup verified on the server. The local export was kept.";
    if (!home_ui.dav_note && home_ui.dav_action==DAV_FETCH) {
        br_dav_clear(&home_ui.dav);
        home_ui.screen=HOME_REVIEW;
        home_ui.index=home_ui.user=0;
        home_ui.http_note=home_ui.folder.slot ?
            "WebDAV export verified. Press A to copy to the free slot or B to leave it on SD." :
            "WebDAV export verified and kept on SD. No free destination.";
    }
    home_ui.dav_action=DAV_IDLE;
}

static void start_home_save(const char *self);
static bool home_dav_input(Browser *b,const char *self,u64 keys) {
    BrSaveDav *dav=&home_ui.dav;
    if (keys&HidNpadButton_B) {
        br_dav_clear(dav);
        home_ui.screen=home_ui.dav_parent;
        home_ui.result=home_ui.before_dav;
        home_ui.job.error=home_ui.before_error;
        return true;
    }
    if (!dav->endpoint[0] || b->recovery_retry || home_ui.game.title!=home_save_title(b)) return false;
    if (dav->count && (keys==HidNpadButton_L || keys==HidNpadButton_R)) {
        dav->index=(dav->index+(keys==HidNpadButton_L ? dav->count-1 : 1))%dav->count;
        home_ui.dav_note=NULL;
        return true;
    }
    BrDavAction action;
    if (keys==HidNpadButton_X && home_dav_can_send()) action=DAV_UPLOAD;
    else if (keys==HidNpadButton_ZR && dav->automatic) action=DAV_QUEUE;
    else if (keys==HidNpadButton_A) action=dav->count ? DAV_FETCH : DAV_LIST;
    else if (keys==HidNpadButton_Y && dav->count) action=DAV_LIST;
    else return false;
    home_ui.dav_online=iz_network_acquire();
    if (!home_ui.dav_online && action!=DAV_QUEUE) {
        home_ui.dav_note="Connect to Wi-Fi and try again.";
        return true;
    }
    home_ui.dav_action=action;
    home_ui.dav_note=NULL;
    atomic_init(&dav->phase,0);
    start_home_save(self);
    if (home_ui.screen!=HOME_RUNNING) {
        home_ui.dav_note="Could not start WebDAV.";
        home_dav_finish();
    }
    return true;
}

#if defined(__SWITCH__) || defined(BR_SAVE_DAV)
// The library owns the worker for this pass. No slot edit or new game can
// start until it has joined. The first idle frame runs only after recovery.
static bool start_direct_queue(Browser *b,const char *self) {
    if (!br_dav_queue_due(self)) return false;
    br_dav_clear(&home_ui.dav);
    home_ui.bulk=home_ui.from_sd=home_ui.reviewing=false;
    home_ui.dav_auto=true;
    home_ui.dav_online=iz_network_acquire();
    home_ui.dav_action=DAV_QUEUE;
    home_ui.dav_note=NULL;
    atomic_init(&home_ui.dav.phase,0);
    start_home_save(self);
    if (home_ui.screen==HOME_RUNNING) b->dialog=DIALOG_HOME_COPY;
    else {
        home_ui.dav_note="Direct backups pending. Reopen WebDAV to retry.";
        home_dav_finish();
        home_ui.dav_auto=false;
        home_ui.screen=HOME_IDLE;
        notice(b,home_ui.dav_note);
    }
    return true;
}
#endif
