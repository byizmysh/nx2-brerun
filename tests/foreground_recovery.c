#include "layered/upstream/lfs_run.h"
#include "layered/recovery_hint.h"
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

enum { DIAG_RECOVERY = 10, LAYERED_RESTORE = 20 };
enum { DIALOG_NONE, DIALOG_LAUNCH_ERROR, DIALOG_DIAGNOSTICS, DIALOG_LAYERED_WAIT };
enum { VIEW_LIBRARY, VIEW_FILES };
typedef struct {
    bool recovery_retry, diagnostic_ok;
    BrRecoveryHint recovery_hint;
    int diagnostic, dialog, view;
    const char *diagnostic_status;
    struct { LfsSupport support; IzPathHost paths_grant; } layered;
    struct { bool active; } layered_work;
} Browser;
static bool answered, pending, file_work, language;
static const char *external_owner;
const char *lfs_external_recovery_notice(void) { return external_owner; }
static int workers, opened;
static const char *expected_app;
static const char *ui_label(const char *text) { return text; }

void lfs_support(LfsSupport *out) { *out = (LfsSupport){.answered=answered, .usable=answered, .protocol=13, .ready_host_pid=answered ? 123 : 0}; }
int lfs_in_place(void) { return pending; }
bool iz_return_pending(void) { return file_work; }
int lfs_language_pending(void) { return language; }
static void iz_layered_log_support(const char *app, const LfsSupport *support) {
    assert(!strcmp(app, expected_app) && !support->usable && support->why[0]);
}
static void open_diagnostics(Browser *b, bool per_game) {
    assert(!per_game);
    ++opened;
    b->dialog = DIALOG_DIAGNOSTICS;
}
static void start_layered_work(Browser *b, const char *app, int action) {
    assert(!b->layered_work.active && !strcmp(app, expected_app) && action == LAYERED_RESTORE);
    ++workers;
    b->layered_work.active = true;
}

#include "../src/layered/recovery_retry.inc"

static void check(const char *app) {
    Browser b = {0};
    expected_app = app;
    workers = opened = 0;
    pending = answered = true;
    file_work = language = false;
    b.layered.paths_grant = (IzPathHost){123,13};
    b.layered.support.confirmed_paths = 1;
    retry_previous_recovery(&b, app);
    assert(!workers && !b.recovery_retry && strstr(b.diagnostic_status, "reopen"));

    assert(!open_pending_recovery(&b));
    for (unsigned boot = 0; boot < 3; boot++) {
        Browser fresh = {0};
        recovery_interrupted(&fresh, app, "Recovery incomplete");
        assert(fresh.recovery_retry && fresh.dialog == DIALOG_NONE && !opened && !workers);
        assert(!fresh.layered.support.usable && !strcmp(fresh.layered.support.why, "Recovery incomplete"));
    }
    recovery_interrupted(&b, app, IZ_RECOVERY_DONOR_OPEN);
    assert(!strcmp(br_recovery_title(&b.recovery_hint),"Donor still open"));
    assert(strstr(br_recovery_action(&b.recovery_hint),"HOME") && !opened && !workers);
    char detail[1024] = "Current owner";
    assert(!br_recovery_append(&b.recovery_hint,detail,3));
    assert(br_recovery_append(&b.recovery_hint,detail,sizeof detail));
    assert(strstr(detail,"Current owner") && strstr(detail,IZ_RECOVERY_DONOR_OPEN));
    char failure[]="Recovery stopped. Returning the donor saves.";
    recovery_interrupted(&b,app,failure);
    memset(failure,0,sizeof failure);
    assert(strstr(b.recovery_hint.reason,"donor saves") && strstr(b.recovery_hint.action,"save backups"));
    recovery_interrupted(&b,app,"Recovery stopped. A system save changed after export.");
    assert(!strcmp(b.recovery_hint.title,"Save changed"));
    recovery_interrupted(&b,app,"Two recovery records. Keep both.");
    assert(!strcmp(b.recovery_hint.title,"Recovery conflict"));
    assert(!opened && !workers);
    b.dialog = DIALOG_LAUNCH_ERROR;
    recovery_interrupted(&b, app, "Donor files are busy");
    assert(b.dialog == DIALOG_LAUNCH_ERROR && !open_pending_recovery(&b));
    b.dialog = DIALOG_NONE;
    b.view = VIEW_FILES;
    assert(!open_pending_recovery(&b));
    b.view = VIEW_LIBRARY;
    assert(open_pending_recovery(&b) && opened == 1 && b.dialog == DIALOG_DIAGNOSTICS);
    assert(b.recovery_retry && b.diagnostic == DIAG_RECOVERY && !b.diagnostic_ok && !workers);
    b.dialog = DIALOG_NONE; // Back does not clear a pending return.
    assert(b.recovery_retry && !b.layered.support.usable);
    assert(open_pending_recovery(&b) && opened == 2 && !workers);
    external_owner = "Restore the donor using the other launcher.";
    retry_previous_recovery(&b, app);
    assert(!workers && !b.diagnostic_ok && b.diagnostic_status == external_owner);
    b.dialog = DIALOG_NONE;
    assert(open_pending_recovery(&b) && b.diagnostic_status == external_owner);
    external_owner = NULL;
    answered = false;
    retry_previous_recovery(&b, app);
    assert(!workers && b.recovery_retry && strstr(b.diagnostic_status, "unavailable"));
    answered = true;
    retry_previous_recovery(&b, app);
    retry_previous_recovery(&b, app);
    assert(workers == 1 && b.layered.support.usable && !b.layered.support.confirmed_paths && !b.layered.paths_grant.pid);
    b.layered_work.active = false;
    recovery_interrupted(&b, app, "Still busy");
    assert(opened == 3 && b.dialog == DIALOG_DIAGNOSTICS && strstr(b.diagnostic_status, "restore log"));
    pending = answered = false;
    file_work = true;
    retry_previous_recovery(&b, app);
    assert(workers == 2);
    b.layered_work.active = false;
    file_work = false;
    language = true;
    retry_previous_recovery(&b, app);
    assert(workers == 3);
    b.layered_work.active = false;
    language = false;
    retry_previous_recovery(&b, app);
    assert(!b.recovery_retry && workers == 3 && b.diagnostic_ok && strstr(b.diagnostic_status, "No recovery"));
    b.dialog = DIALOG_NONE;
    assert(!open_pending_recovery(&b));
    b.dialog = DIALOG_LAYERED_WAIT;
    recovery_interrupted(&b, app, "Manual file return failed");
    assert(opened == 4 && b.dialog == DIALOG_DIAGNOSTICS && b.diagnostic == DIAG_RECOVERY);
}

int main(void) {
    check("sdmc:/switch/nx2-brerun/nx2-brerun.nro");
    check("sdmc:/iz2s/modules/nx2-brerun/launcher.nro");
    puts("Foreground recovery: both entries, busy retry, unavailable host, one worker, file journals and untouched new sessions passed.");
}
