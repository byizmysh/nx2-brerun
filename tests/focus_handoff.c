#include "library_cache.h"
#include "layered/launch_observation.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static const IzLibraryFocus previous = {"Games/Previous.nsz", 90};
static const IzLibraryFocus next = {"Games/Next.nsz", 170};
static const IzLibraryFocus alternate = {"Games/Alternate.nsz", 170};
enum Request { ACCEPTED, REFUSED, MANUAL_HOME, RESTART_ACCEPTED, RESTART_FALLBACK, EARLY_RESTART, SAVE_JOURNAL_ERROR };
enum Fault { OK, FULL, SYNC_FAIL, RENAME_FAIL, EXIT_DURING_WRITE, EXIT_AFTER_RENAME };
static enum Request request;
static enum Fault fault, on_refusal;
static unsigned sends, restarts, faults;
static unsigned observation_reads;
static unsigned save_promotions, save_rollbacks;

size_t __real_fwrite(const void *, size_t, size_t, FILE *);
int __real_fsync(int);
int __real_rename(const char *, const char *);
size_t __wrap_fwrite(const void *p, size_t size, size_t count, FILE *out) {
    if (fault == EXIT_DURING_WRITE) {
        size_t half = size * count / 2;
        assert(half && __real_fwrite(p,1,half,out) == half && !fflush(out));
        _exit(31);
    }
    if (fault == FULL) { ++faults; errno = ENOSPC; return 0; }
    return __real_fwrite(p, size, count, out);
}
int __wrap_fsync(int fd) {
    if (fault == SYNC_FAIL) { ++faults; errno = ENOSPC; return -1; }
    return __real_fsync(fd);
}
int __wrap_rename(const char *old, const char *to) {
    if (fault == RENAME_FAIL) { ++faults; errno = EIO; return -1; }
    int result = __real_rename(old, to);
    if (fault == EXIT_AFTER_RENAME) { assert(!result); _exit(32); }
    return result;
}

typedef struct {
    IzLibraryFocus launch_focus;
    uint64_t focus_revision;
    const char *self;
    int result;
} LayeredWork;
typedef struct { char cache_dir[512]; LayeredWork layered_work; } Browser;
typedef struct { char message[512]; } Session;
typedef struct { int saves; } FlowState;
typedef unsigned Result;
static bool commit_swap_phase(const FlowState *s) {
    assert(s->saves == 1 && !observation_reads && !save_promotions);
    ++save_promotions;
    return request != SAVE_JOURNAL_ERROR;
}
static void flow_put_back(bool rollback) {
    assert(rollback && request == SAVE_JOURNAL_ERROR && save_promotions == 1);
    ++save_rollbacks;
}
static Result appletRequestLaunchApplication(uint64_t id, const void *arg) {
    assert(id && !arg);
    assert(save_promotions == 1);
    assert(observation_reads == (request == RESTART_FALLBACK ? 2 : 1));
    ++sends;
    if (request == REFUSED) fault = on_refusal;
    return request == REFUSED;
}
static Result appletRestartProgram(const void *ptr, size_t size) {
    assert(!ptr && !size);
    assert(save_promotions == 1);
    assert(observation_reads == 1);
    ++restarts;
    if (request == EARLY_RESTART) _exit(33);
    return request == RESTART_FALLBACK;
}
void iz_read_launch_observation(IzLaunchObservation *sample) {
    *sample = (IzLaunchObservation){.valid=true, .event={.observed=++observation_reads}};
}
static bool record_launch_observation(const IzLaunchObservation *before, const IzLaunchObservation *after, bool accepted) {
    if (!before) {
        assert(!after && accepted && !observation_reads && !save_promotions);
    } else {
        assert(before->valid && before->event.observed == (request == RESTART_FALLBACK ? 2 : 1));
        if (accepted) assert(after->valid && after->event.observed == before->event.observed + 1);
        else assert(!after->valid && observation_reads == 1);
    }
    return true;
}
#define R_SUCCEEDED(rc) ((rc) == 0)
#define R_FAILED(rc) ((rc) != 0)
#define folder_of(id) (id)
#define say(...) ((void)0)
#define iz_write_launch_observation(g, preview, run, before, after, state, mods, allow) \
    record_launch_observation(before, after, allow)
#define iz_layered_log_step(...) ((void)0)
#include "observer.inc"

// Preparatory filesystem work is outside this test. Only the system requests
// are substituted from the moment the launch is ready to hand over.
static int iz_layered_start(Session *l, const char *self, LfsHandoffObserver handoff, void *context) {
    assert(self);
    LfsGame game = {.name="Fixture"};
#include "route.inc"
    const LfsGame *g = &game;
    const bool card_out = request == MANUAL_HOME;
    const bool restart = request == RESTART_ACCEPTED || request == RESTART_FALLBACK || request == EARLY_RESTART;
    const unsigned donor = 4, host = restart ? donor : 7;
    const char *dname = "Installed";
    char *msg = l->message;
    size_t size = sizeof l->message;
    int result = -1;
    bool reached_launch = false;
    FlowState s = {.saves=2};
    observation_reads = save_promotions = save_rollbacks = 0;
#include "request.inc"
end:
    assert(save_promotions == 1 && (save_rollbacks == 1) == (request == SAVE_JOURNAL_ERROR));
    assert(reached_launch == (request != SAVE_JOURNAL_ERROR));
    return result;
}
static int launch(const char *dir, enum Request mode) {
    Browser state = {.layered_work={.launch_focus=next,.self="BreRun"}};
    assert(strlen(dir) < sizeof state.cache_dir);
    strcpy(state.cache_dir, dir);
    Browser *b = &state;
    LayeredWork *work = &b->layered_work;
    Session session = {0}, *l = &session;
    request = mode;
    enum { LAYERED_LAUNCH = 1 };
    switch (LAYERED_LAUNCH) {
#include "work.inc"
    }
    return work->result;
}
static void expect(const char *dir, const IzLibraryFocus *wanted) {
    IzLibraryFocus found = {0};
    assert(iz_library_focus_read(dir, &found));
    assert(!strcmp(found.path, wanted->path) && found.offset == wanted->offset);
}
static void setup(const char *dir) {
    assert(!mkdir(dir, 0700));
    assert(iz_library_focus_write(dir, &previous));
}
static void normal(const char *dir, enum Request mode, int result, unsigned launches, unsigned starts) {
    setup(dir);
    sends = restarts = 0;
    assert(launch(dir,mode) == result && sends == launches && restarts == starts);
    expect(dir,(mode == REFUSED || mode == SAVE_JOURNAL_ERROR) ? &previous : &next);
}
static void failed_write(const char *dir, enum Fault how) {
    setup(dir);
    faults = 0;
    fault = how;
    assert(launch(dir,ACCEPTED) == 0 && faults);
    fault = OK;
    expect(dir,&previous);
    assert(launch(dir,ACCEPTED) == 0);
    expect(dir,&next);
}
static void failed_rollback(const char *dir, enum Fault how) {
    setup(dir);
    faults = 0;
    on_refusal = how;
    assert(launch(dir,REFUSED) == 1 && faults);
    fault = on_refusal = OK;
    expect(dir,&previous);
    assert(launch(dir,ACCEPTED) == 0);
    expect(dir,&next);
}
static void interrupted(const char *dir, enum Fault how, enum Request mode, int code, const IzLibraryFocus *wanted) {
    setup(dir);
    pid_t pid = fork();
    assert(pid >= 0);
    if (!pid) {
        fault = how;
        launch(dir, mode);
        _exit(1); // the designated interruption must bypass ordinary function return
    }
    int status;
    assert(waitpid(pid,&status,0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == code);
    expect(dir,wanted);
    if (wanted == &previous) {
        assert(launch(dir,ACCEPTED) == 0);
        expect(dir,&next);
    }
}
int main(void) {
    normal("accepted",ACCEPTED,0,1,0);
    normal("declined",REFUSED,1,1,0);
    normal("manual",MANUAL_HOME,1,0,0);
    normal("save-journal-error",SAVE_JOURNAL_ERROR,-1,0,0);
    normal("restart-accepted",RESTART_ACCEPTED,0,0,1);
    normal("restart-fallback",RESTART_FALLBACK,0,1,1);
    interrupted("restart",OK,EARLY_RESTART,33,&next);
    interrupted("torn",EXIT_DURING_WRITE,ACCEPTED,31,&previous);
    interrupted("committed",EXIT_AFTER_RENAME,ACCEPTED,32,&next);
    failed_write("full",FULL);
    failed_write("sync",SYNC_FAIL);
    failed_write("rename",RENAME_FAIL);
    failed_rollback("rollback-full",FULL);
    failed_rollback("rollback-sync",SYNC_FAIL);
    failed_rollback("rollback-rename",RENAME_FAIL);

    setup("stale");
    uint64_t first = iz_library_focus_write("stale",&next);
    assert(first);
    iz_library_focus_cancel("stale",first,&next);
    expect("stale",&previous);
    uint64_t second = iz_library_focus_write("stale",&alternate);
    assert(second);
    iz_library_focus_cancel("stale",first,&next);
    expect("stale",&alternate);
    IzLibraryFocus wrong_offset = alternate;
    ++wrong_offset.offset;
    iz_library_focus_cancel("stale",second,&wrong_offset);
    expect("stale",&alternate);
    iz_library_focus_cancel("stale",second,&alternate);
    expect("stale",&previous);
    setup("newer");
    uint64_t older_request = iz_library_focus_write("newer",&next);
    uint64_t newer_request = iz_library_focus_write("newer",&alternate);
    assert(older_request && newer_request && older_request != newer_request);
    iz_library_focus_cancel("newer",older_request,&next);
    expect("newer",&alternate);
    iz_library_focus_cancel("newer",newer_request,&alternate);
    expect("newer",&next); // a stale rejection also preserved the fallback
    // Re-launching the same card with the same offset creates no pending change.
    assert(launch("newer",REFUSED) == 1);
    expect("newer",&next);
    setup("retry");
    first = iz_library_focus_write("retry",&next);
    iz_library_focus_cancel("retry",first,&next);
    expect("retry",&previous);
    second = iz_library_focus_write("retry",&next);
    assert(first && second && first != second);
    iz_library_focus_cancel("retry",first,&next); // same path and offset, different attempt
    expect("retry",&next);

    assert(!mkdir("first-ever",0700));
    IzLibraryFocus empty = {0};
    first = iz_library_focus_write("first-ever",&next);
    iz_library_focus_cancel("first-ever",first,&next);
    assert(!iz_library_focus_read("first-ever",&empty));
    second = iz_library_focus_write("first-ever",&next);
    assert(first && second && first != second);
    iz_library_focus_cancel("first-ever",first,&next);
    expect("first-ever",&next);
    setup("damaged");
    uint64_t damaged = iz_library_focus_write("damaged",&next);
    assert(damaged);
    char file[128];
    snprintf(file,sizeof file,"damaged/focus.%u",(unsigned)(damaged & 1));
    assert(!truncate(file,12));
    expect("damaged",&previous);
    assert(launch("damaged",ACCEPTED) == 0);
    expect("damaged",&next);
    return 0;
}
