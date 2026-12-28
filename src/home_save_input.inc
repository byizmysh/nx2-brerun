// SPDX-License-Identifier: GPL-2.0-only
#ifdef BR_DAV_UI
#include "home_save_dav.inc"
#endif
static void home_save_thread(void *arg) {
    (void)arg;
#ifdef BR_DAV_UI
    if (home_ui.dav_action) { home_dav_run(); return; }
#endif
#if defined(__SWITCH__) || defined(BR_SAVE_ZIP)
    if (home_ui.downloading) {
        home_ui.result=(home_ui.usb_share ? iz_share_export_usb : iz_download_export)(
            &home_ui.http,&home_ui.folder,&home_ui.job.stop)
            ? IZ_SAVE_BACKUP_DONE : IZ_SAVE_BACKUP_ERROR;
        atomic_store(&home_ui.finished,true);
        return;
    }
#endif
    const char *self=home_ui.default_app ? NULL : home_ui.self;
    home_ui.result=home_ui.bulk ? br_batch_backup(self,&home_ui.job,&home_ui.batch,home_ui.reviewing) :
        home_ui.from_sd ?
        br_folder_import(self,home_ui.game,&home_ui.job,&home_ui.folder,home_ui.index,home_ui.reviewing) :
        br_home_import(self,home_ui.game,&home_ui.job);
    atomic_store(&home_ui.finished,true);
}

static void finish_home_save(void) {
    if (home_ui.screen==HOME_RUNNING) {
        if (!atomic_load(&home_ui.finished)) atomic_store(&home_ui.job.stop,true);
        threadWaitForExit(&home_ui.thread);
        threadClose(&home_ui.thread);
    }
#ifdef BR_DAV_UI
    if (home_ui.dav_action) { home_dav_finish(); return; }
#endif
#if defined(__SWITCH__) || defined(BR_SAVE_ZIP)
    if (home_ui.downloading) {
        if (!home_ui.usb_share) iz_network_release();
        home_ui.downloading=false;
        if (home_ui.usb_share) {
            if (!atomic_load(&home_ui.http.state) && atomic_load(&home_ui.job.stop))
                home_ui.http_note="USB sharing canceled before the ZIP was available.";
            else home_ui.http_note=home_ui.result==IZ_SAVE_BACKUP_DONE
                ? "USB closed. Check the ZIP on your computer."
                : "Could not finish sharing the ZIP. Check the SD card and reconnect USB.";
        } else home_ui.http_note=home_ui.result==IZ_SAVE_BACKUP_DONE ? "ZIP sent. The link is now closed." :
            atomic_load(&home_ui.job.stop) ? "Download canceled. The saved data is unchanged." :
            "Download stopped or timed out. Press X to get a new link.";
        home_ui.screen=HOME_REVIEW;
        return;
    }
#endif
    home_ui.screen=HOME_IDLE;
}

// On application exit a finished remote lookup may still own a list.
static void close_home_save(void) {
    finish_home_save();
#ifdef BR_DAV_UI
    br_dav_clear(&home_ui.dav);
    home_ui.dav_auto=false;
#endif
    br_batch_clear(&home_ui.batch);
    home_ui.screen=HOME_IDLE;
}

static void start_home_save(const char *self) {
    BrHomeSave *job=&home_ui.job;
#if defined(__SWITCH__) || defined(BR_SAVE_ZIP)
    home_ui.http_note=NULL;
#endif
    atomic_init(&job->stop,false);
    atomic_init(&job->total,0);
    atomic_init(&job->done,0);
    atomic_init(&job->phase,BR_HOME_LOOKUP);
    atomic_init(&home_ui.finished,false);
    home_ui.result=IZ_SAVE_BACKUP_ERROR;
    home_ui.screen=HOME_RESULT;
    home_ui.phase=BR_HOME_LOOKUP;
    home_ui.percent=0;
    job->slot=0;
    job->error="Could not start the copy. No slot created.";
    home_ui.default_app=!self;
    if (self && strlen(self)>=sizeof home_ui.self) return;
    if (self) strcpy(home_ui.self,self);
    if (R_FAILED(threadCreate(&home_ui.thread,home_save_thread,NULL,NULL,0x80000,0x32,-2))) return;
    if (R_FAILED(threadStart(&home_ui.thread))) { threadClose(&home_ui.thread); return; }
    home_ui.screen=HOME_RUNNING;
}

static bool home_input(Browser *b,const char *self,u64 keys) {
    if (b->dialog!=DIALOG_HOME_COPY) {
        if ((keys!=HidNpadButton_ZL && keys!=HidNpadButton_ZR) || !home_available(b)) return false;
        home_ui.bulk=false;
        home_ui.from_sd=home_ui.reviewing=keys==HidNpadButton_ZR;
        home_ui.index=home_ui.user=0;
        home_ui.folder=(IzSaveFolder){0};
        home_ui.game=(IzSaveHistoryGame){.title=home_save_title(b),.host=b->host_program_id,
                                         .switch1=b->options_game.switch1};
        home_ui.parent=b->dialog;
        home_ui.screen=HOME_REVIEW;
        b->dialog=DIALOG_HOME_COPY;
        if (home_ui.from_sd) start_home_save(self);
        return true;
    }
    BrHomeSave *job=&home_ui.job;
    if (home_ui.screen==HOME_RUNNING) {
        if (atomic_load(&home_ui.finished)) {
            finish_home_save();
#ifdef BR_DAV_UI
            if (home_ui.dav_auto) {
                home_ui.dav_auto=false;
                home_ui.screen=HOME_IDLE;
                b->dialog=DIALOG_NONE;
                notice(b,home_ui.dav_note);
                return true;
            }
#endif
            if (home_ui.screen==HOME_REVIEW || home_ui.screen==HOME_DAV) return true;
            home_ui.screen=home_ui.reviewing && home_ui.result==IZ_SAVE_BACKUP_DONE ? HOME_REVIEW : HOME_RESULT;
            return true;
        }
#if defined(__SWITCH__) || defined(BR_SAVE_ZIP)
        if (home_ui.downloading) {
            if (keys&HidNpadButton_B) atomic_store(&job->stop,true);
            unsigned state=atomic_load(&home_ui.http.state);
            bool changed=state!=home_ui.http_state || (keys&HidNpadButton_B);
            home_ui.http_state=state;
            return changed;
        }
#endif
#ifdef BR_DAV_UI
        if (home_ui.dav_action) {
            if (keys&HidNpadButton_B) atomic_store(&job->stop,true);
            unsigned state=atomic_load(&home_ui.dav.phase);
            bool changed=state!=home_ui.phase || (keys&HidNpadButton_B);
            home_ui.phase=state;
            return changed;
        }
#endif
        unsigned phase=atomic_load(&job->phase);
        uint64_t done=atomic_load(&job->done), total=atomic_load(&job->total);
        unsigned percent=total ? (unsigned)(100.0*(double)(done>total ? total : done)/(double)total) : 0;
        bool redraw=phase!=home_ui.phase || percent!=home_ui.percent;
        home_ui.phase=phase;
        home_ui.percent=percent;
        if ((keys&HidNpadButton_B) && phase!=BR_HOME_COMMIT && !atomic_exchange(&job->stop,true)) redraw=true;
        return redraw;
    }
    if (home_ui.bulk) {
        if (keys==HidNpadButton_A && home_ui.screen==HOME_REVIEW && !b->recovery_retry) {
            home_ui.reviewing=false;
            start_home_save(self);
        } else if (keys&HidNpadButton_B) {
            br_batch_clear(&home_ui.batch);
            home_ui.screen=HOME_IDLE;
            home_ui.bulk=false;
            b->dialog=home_ui.parent;
        } else return false;
        return true;
    }
#ifdef BR_DAV_UI
    if (home_ui.screen==HOME_DAV) return home_dav_input(b,self,keys);
    if (home_ui.from_sd && home_ui.reviewing && keys==HidNpadButton_Minus &&
        !b->recovery_retry && home_ui.game.title==home_save_title(b)) {
        home_ui.dav_parent=home_ui.screen;
        home_ui.before_dav=home_ui.result;
        home_ui.before_error=job->error;
        home_ui.dav_note=NULL;
        br_dav_endpoint(&home_ui.dav);
        home_ui.screen=HOME_DAV;
        return true;
    }
#endif
    if (home_ui.from_sd && home_ui.reviewing) {
        const IzSaveFolder *f=&home_ui.folder;
#if defined(__SWITCH__) || defined(BR_SAVE_ZIP)
        if (home_ui.screen==HOME_REVIEW && (keys==HidNpadButton_X || keys==HidNpadButton_ZL) && !f->external && !f->direct &&
            f->title==home_save_title(b) && !b->recovery_retry) {
            home_ui.usb_share=keys==HidNpadButton_ZL;
            if (!home_ui.usb_share && !iz_network_acquire()) {
                home_ui.http_note="Connect to a trusted Wi-Fi network and try again.";
                return true;
            }
            home_ui.downloading=true;
            home_ui.http_state=0;
            atomic_init(&home_ui.http.state,0);
            home_ui.http.address=home_ui.usb_share ? 0 : (uint32_t)gethostid();
            home_ui.http.port=38618;
            home_ui.http.token=randomGet64();
            start_home_save(self);
            if (home_ui.screen!=HOME_RUNNING) finish_home_save();
            return true;
        }
#endif
        if (f->count>1 && (keys==HidNpadButton_L || keys==HidNpadButton_R)) {
            home_ui.index=(f->index+(keys==HidNpadButton_L ? f->count-1 : 1))%f->count;
            home_ui.user=0;
            start_home_save(self);
            return true;
        }
        if (home_ui.screen==HOME_REVIEW && f->profiles>1 && keys==HidNpadButton_Y) {
            home_ui.user=(home_ui.user+1)%f->profiles;
            return true;
        }
    }
    if (keys&HidNpadButton_B) {
        b->dialog=home_ui.parent;
        if (home_ui.screen==HOME_RESULT && job->slot && b->dialog==DIALOG_SWITCH_SAVES) open_saves(b);
    } else if (keys==HidNpadButton_A && home_ui.screen==HOME_REVIEW) {
        if (home_ui.from_sd && !home_ui.folder.slot) return false;
        if (home_save_title(b)!=home_ui.game.title || b->recovery_retry) b->dialog=home_ui.parent;
        else { home_ui.reviewing=false; start_home_save(self); return true; }
    } else if (keys==HidNpadButton_A && home_ui.screen==HOME_RESULT &&
               home_ui.result==IZ_SAVE_BACKUP_DONE && job->slot) {
        open_saves(b);
        if (home_ui.from_sd && home_ui.folder.direct) {
            b->direct_cursor=job->slot;
            b->dialog=DIALOG_DIRECT_SLOT;
        } else open_save_history_at(b,self,job->slot);
    } else return false;
    home_ui.screen=HOME_IDLE;
    return true;
}
