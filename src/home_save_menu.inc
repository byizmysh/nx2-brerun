// SPDX-License-Identifier: GPL-2.0-only
// One operation at a time. Only progress and cancel cross the thread boundary
// until the worker has been joined.
#if defined(__SWITCH__) || defined(BR_SAVE_DAV)
#include "save_dav.h"
#define BR_DAV_UI 1
#endif
typedef enum { HOME_IDLE, HOME_REVIEW, HOME_RUNNING, HOME_RESULT, HOME_DAV } HomeScreen;
static struct {
    Thread thread;
    Dialog parent;
    HomeScreen screen;
    IzSaveHistoryGame game;
    BrHomeSave job;
    atomic_bool finished;
    char self[IZ_HISTORY_PATH];
    bool default_app, from_sd, reviewing, bulk;
    BrBackupBatch batch;
#if defined(__SWITCH__) || defined(BR_SAVE_ZIP)
    IzSaveDownload http;
    bool downloading,usb_share;
    unsigned http_state;
    const char *http_note;
#endif
#ifdef BR_DAV_UI
    BrSaveDav dav;
    BrDavAction dav_action;
    bool dav_online,dav_auto;
    HomeScreen dav_parent;
    IzSaveBackupResult before_dav;
    const char *dav_note,*before_error;
#endif
    unsigned index, user;
    IzSaveFolder folder;
    IzSaveBackupResult result;
    unsigned phase, percent;
} home_ui;

#ifdef BR_DAV_UI
static bool home_dav_can_send(void) {
    return home_ui.dav_parent==HOME_REVIEW && !home_ui.folder.external && !home_ui.folder.direct &&
        home_ui.folder.title==home_ui.game.title && home_ui.folder.digest[0];
}
#endif

static uint64_t home_save_title(const Browser *b) {
    return br_save_title(b->options_game.title_id,b->options_game.nup,b->options_game.switch2_edition);
}

static bool home_available(const Browser *b) {
    uint64_t id=home_save_title(b);
    if (b->recovery_retry || (id&0xfff) || ((id>>56)!=1 && (id>>56)!=4)) return false;
    return (b->dialog==DIALOG_OPTIONS && !b->options_from_layered && b->game_option==GAME_OPTION_SAVES) ||
           (b->dialog==DIALOG_SWITCH_SAVES && !b->switch_saves_loading);
}
