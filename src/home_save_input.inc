// SPDX-License-Identifier: GPL-2.0-only
static void home_save_thread(void *arg) {
    (void)arg;
    home_ui.result=br_home_import(home_ui.default_app ? NULL : home_ui.self,home_ui.game,&home_ui.job);
    atomic_store(&home_ui.finished,true);
}

static void finish_home_save(void) {
    if (home_ui.screen==HOME_RUNNING) {
        if (!atomic_load(&home_ui.finished)) atomic_store(&home_ui.job.stop,true);
        threadWaitForExit(&home_ui.thread);
        threadClose(&home_ui.thread);
    }
    home_ui.screen=HOME_IDLE;
}

static void start_home_save(const char *self) {
    BrHomeSave *job=&home_ui.job;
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
        if (keys!=HidNpadButton_ZL || !home_available(b)) return false;
        home_ui.game=(IzSaveHistoryGame){.title=b->options_game.title_id,.host=b->host_program_id,
                                         .switch1=b->options_game.switch1};
        home_ui.parent=b->dialog;
        home_ui.screen=HOME_REVIEW;
        b->dialog=DIALOG_HOME_COPY;
        return true;
    }
    BrHomeSave *job=&home_ui.job;
    if (home_ui.screen==HOME_RUNNING) {
        if (atomic_load(&home_ui.finished)) {
            finish_home_save();
            home_ui.screen=HOME_RESULT;
            return true;
        }
        unsigned phase=atomic_load(&job->phase);
        uint64_t done=atomic_load(&job->done), total=atomic_load(&job->total);
        unsigned percent=total ? (unsigned)(100.0*(double)(done>total ? total : done)/(double)total) : 0;
        bool redraw=phase!=home_ui.phase || percent!=home_ui.percent;
        home_ui.phase=phase;
        home_ui.percent=percent;
        if ((keys&HidNpadButton_B) && phase!=BR_HOME_COMMIT && !atomic_exchange(&job->stop,true)) redraw=true;
        return redraw;
    }
    if (keys&HidNpadButton_B) {
        b->dialog=home_ui.parent;
        if (home_ui.screen==HOME_RESULT && job->slot && b->dialog==DIALOG_SWITCH_SAVES) open_saves(b);
    } else if (keys==HidNpadButton_A && home_ui.screen==HOME_REVIEW) {
        if (b->options_game.title_id!=home_ui.game.title || b->recovery_retry) b->dialog=home_ui.parent;
        else { start_home_save(self); return true; }
    } else if (keys==HidNpadButton_A && home_ui.screen==HOME_RESULT &&
               home_ui.result==IZ_SAVE_BACKUP_DONE && job->slot) {
        open_saves(b);
        open_save_history_at(b,self,job->slot);
    } else return false;
    home_ui.screen=HOME_IDLE;
    return true;
}
