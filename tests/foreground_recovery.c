#include "layered/upstream/lfs_run.h"
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

enum { DIAG_RECOVERY = 10, LAYERED_RESTORE = 20 };
typedef struct {
    bool recovery_retry, diagnostic_ok;
    int diagnostic;
    const char *diagnostic_status;
    struct { LfsSupport support; IzPathHost paths_grant; } layered;
    struct { bool active; } layered_work;
} Browser;
static bool answered, pending, file_work, language;
static int workers;
static const char *expected_app;
static const char *ui_label(const char *text) { return text; }

void lfs_support(LfsSupport *out) { *out = (LfsSupport){.answered=answered, .usable=answered, .protocol=13, .ready_host_pid=answered ? 123 : 0}; }
int lfs_in_place(void) { return pending; }
static int iz_return_pending(void) { return file_work; }
int lfs_language_pending(void) { return language; }
static void iz_layered_log_support(const char *app, const LfsSupport *support) {
    assert(!strcmp(app, expected_app) && !support->usable && support->why[0]);
}
static void open_diagnostics(Browser *b, bool per_game) { (void)b; assert(!per_game); }
static void notice(Browser *b, const char *reason) { (void)b; assert(reason[0]); }
static void start_layered_work(Browser *b, const char *app, int action) {
    assert(!b->layered_work.active && !strcmp(app, expected_app) && action == LAYERED_RESTORE);
    ++workers;
    b->layered_work.active = true;
}

#include "../src/layered/recovery_retry.inc"

static void check(const char *app) {
    Browser b = {0};
    expected_app = app;
    workers = 0;
    pending = answered = true;
    file_work = language = false;
    b.layered.paths_grant = (IzPathHost){123,13};
    b.layered.support.confirmed_paths = 1;
    retry_previous_recovery(&b, app);
    assert(!workers && !b.recovery_retry && strstr(b.diagnostic_status, "reopen"));

    recovery_interrupted(&b, app, "Donor files are busy");
    assert(b.recovery_retry && b.diagnostic == DIAG_RECOVERY && !b.diagnostic_ok && !workers);
    answered = false;
    retry_previous_recovery(&b, app);
    assert(!workers && b.recovery_retry && strstr(b.diagnostic_status, "unavailable"));
    answered = true;
    retry_previous_recovery(&b, app);
    retry_previous_recovery(&b, app);
    assert(workers == 1 && b.layered.support.usable && !b.layered.support.confirmed_paths && !b.layered.paths_grant.pid);
    b.layered_work.active = false;
    recovery_interrupted(&b, app, "Still busy");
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
}

int main(void) {
    check("sdmc:/switch/nx2-brerun/nx2-brerun.nro");
    check("sdmc:/iz2s/modules/nx2-brerun/launcher.nro");
    puts("Foreground recovery: both entries, busy retry, unavailable host, one worker, file journals and untouched new sessions passed.");
}
