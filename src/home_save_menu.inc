// SPDX-License-Identifier: GPL-2.0-only
// One operation at a time. Only progress and cancel cross the thread boundary
// until the worker has been joined.
typedef enum { HOME_IDLE, HOME_REVIEW, HOME_RUNNING, HOME_RESULT } HomeScreen;
static struct {
    Thread thread;
    Dialog parent;
    HomeScreen screen;
    IzSaveHistoryGame game;
    BrHomeSave job;
    atomic_bool finished;
    char self[IZ_HISTORY_PATH];
    bool default_app;
    IzSaveBackupResult result;
    unsigned phase, percent;
} home_ui;

static bool home_available(const Browser *b) {
    uint64_t id=b->options_game.title_id;
    if (b->recovery_retry || (id&0xfff) || ((id>>56)!=1 && (id>>56)!=4)) return false;
    return (b->dialog==DIALOG_OPTIONS && !b->options_from_layered && b->game_option==GAME_OPTION_SAVES) ||
           (b->dialog==DIALOG_SWITCH_SAVES && !b->switch_saves_loading);
}
