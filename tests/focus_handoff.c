#include "library_cache.h"
#include "layered/launch_observation.h"
#include "layered/split_romfs.h"
#include <assert.h>
static void br_stage(const char *label) { assert(label && *label); }
#include <errno.h>
#include <stdio.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static const IzLibraryFocus previous = {"Games/Previous.nsz", 90, 0};
static const IzLibraryFocus next = {"Games/Next.nsz", 170, 0};
static const IzLibraryFocus alternate = {"Games/Alternate.nsz", 170, 0};
enum Request { ACCEPTED, REFUSED, MANUAL_HOME, RESTART_ACCEPTED, RESTART_FALLBACK, EARLY_RESTART, SAVE_JOURNAL_ERROR,
               NATIVE_SD, NATIVE_SAME_HOST, EDITION_SAME_HOST, EDITION_RESTART_FALLBACK, NATIVE_SWAP,
               NATIVE_REFUSED, NATIVE_SAME_REFUSED, NATIVE_PENDING };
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
typedef struct {
    char message[512];
    LfsUserSelector select_user;
    bool sibling_parts;
    const char *folder;
    uint64_t id;
    struct { uint64_t bytes; unsigned romfs_parts; } metadata;
} Session;
static enum { UNSPLIT, DONOR_PENDING, LANGUAGE_PENDING, STAGE_FAILED, STAGE_OK } split;
static unsigned stages, preparations;
int lfs_in_place(void) { return split == DONOR_PENDING; }
int lfs_language_pending(void) { return split == LANGUAGE_PENDING; }
bool iz_split_stage(const char *home, uint64_t title, uint64_t bytes, unsigned parts, char *error, size_t room) {
    assert(!strcmp(home, "Games/Split") && title == UINT64_C(0x0400486024dec000));
    assert(bytes == UINT64_C(26251385180) && parts == 13 && error && room);
    assert(!preparations && (split == STAGE_FAILED || split == STAGE_OK));
    ++stages;
    return split == STAGE_OK;
}
typedef struct { int saves; } BrLaunchState;
typedef unsigned Result;
typedef struct { uint64_t uid[2]; } AccountUid;
static bool accountUidIsValid(const AccountUid *user) { return user->uid[0] || user->uid[1]; }
static unsigned picks;
static enum { SELECT, CANCEL, APPLET_FAILED, RESTORE_PENDING } picker;
static unsigned policy;
static bool with_user(void) {
    return request >= NATIVE_SD && request != EDITION_SAME_HOST && request != EDITION_RESTART_FALLBACK;
}
static uint32_t layered_select_user(void *context, uint64_t uid[2]) {
    assert(context && with_user() && !*uid && !uid[1] && !save_promotions && !observation_reads);
    ++picks;
    if (picker == APPLET_FAILED) { uid[0] = 123; return 42; }
    if (picker == SELECT) { uid[0] = 17; uid[1] = policy + 7; }
    return 0;
}
static bool commit_swap_phase(const BrLaunchState *s) {
    assert(s->saves == 1 && !observation_reads && !save_promotions);
    ++save_promotions;
    return request != SAVE_JOURNAL_ERROR;
}
static bool uses_exchange(void) {
    return request < NATIVE_SD || request == NATIVE_SWAP || request == NATIVE_PENDING;
}
static bool restart_fallback(void) {
    return request == RESTART_FALLBACK || request == EDITION_RESTART_FALLBACK;
}
static uint64_t expected_donor(void) {
    return request >= NATIVE_SD ? UINT64_C(0x040012f028bc2000) : UINT64_C(0x0100b04011742000);
}
static char recovery_save_warning[100];
static int br_lfs_put_back(bool rollback) {
    assert(rollback && (picker || request == SAVE_JOURNAL_ERROR || request >= NATIVE_REFUSED));
    assert(save_promotions == (!picker && uses_exchange()));
    ++save_rollbacks;
    return request == NATIVE_PENDING || picker == RESTORE_PENDING ? -1 : 0;
}
static Result appletRequestLaunchApplicationWithUserAndArgumentForDebug(uint64_t id, const AccountUid *who,
        int count, bool arg, const void *buf, size_t size) {
    assert(with_user() && id == expected_donor() && picks == 1 && observation_reads == 1);
    assert(count == 1 && who->uid[0] == 17 && who->uid[1] == policy + 7 && !arg && !buf && !size);
    assert(save_promotions == uses_exchange());
    ++sends;
    return request >= NATIVE_REFUSED ? 0x1234 : 0;
}
static Result appletRequestLaunchApplication(uint64_t id, const void *arg) {
    assert(!with_user());
    assert(id == expected_donor() && !arg);
    assert(save_promotions == uses_exchange());
    assert(observation_reads == (restart_fallback() ? 2 : 1));
    ++sends;
    if (request == REFUSED) fault = on_refusal;
    return request >= NATIVE_REFUSED ? 0x1234 : request == REFUSED;
}
static Result appletRestartProgram(const void *ptr, size_t size) {
    assert(!with_user());
    assert(!ptr && !size);
    assert(save_promotions == uses_exchange());
    assert(observation_reads == 1);
    ++restarts;
    if (request == EARLY_RESTART) _exit(33);
    return restart_fallback();
}
void iz_read_launch_observation(IzLaunchObservation *sample) {
    *sample = (IzLaunchObservation){.valid=true, .event={.observed=++observation_reads}};
}
static bool record_launch_observation(const IzLaunchObservation *before, const IzLaunchObservation *after, bool accepted) {
    if (!before) {
        assert(!after && accepted && !observation_reads && !save_promotions);
    } else {
        assert(before->valid && before->event.observed == (restart_fallback() ? 2 : 1));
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
    assert(!l->sibling_parts);
    ++preparations;
    assert(self);
    LfsGame game = {.name="Fixture"};
#include "route.inc"
    const LfsGame *g = &game;
    const bool card_out = request == MANUAL_HOME;
    const bool same = request == RESTART_ACCEPTED || restart_fallback() || request == EARLY_RESTART ||
        request == NATIVE_SAME_HOST || request == NATIVE_SAME_REFUSED || request == EDITION_SAME_HOST;
    const uint64_t donor = expected_donor(), host = same ? donor : UINT64_C(0x040013c00e930000);
    game.title = with_user() ? UINT64_C(0x04008e001f098000) : UINT64_C(0x0100cd801ce5e000);
    game.require_user = with_user();
    game.select_user = l->select_user;
    LfsPreview state = {.startup_user={.read=policy<3, .mode=policy}}, *preview = &state;
    const char *report_step = NULL;
    game.kind = request == EDITION_SAME_HOST || request == EDITION_RESTART_FALLBACK ? 3 : request >= NATIVE_SD ? 2 : 1;
    game.sdsaves = !uses_exchange();
    const char *dname = "Installed";
    char *msg = l->message;
    size_t size = sizeof l->message;
    int result = -1;
    bool reached_launch = false;
    BrLaunchState s = {.saves=uses_exchange() ? 2 : 0};
    picks = observation_reads = save_promotions = save_rollbacks = 0;
#include "pick.inc"
    assert(preview->user_selected == with_user());
#include "request.inc"
end:
    assert(picks == with_user() && !!report_step == with_user());
    if (picker) {
        assert(!preview->user_selected && !reached_launch && !save_promotions && save_rollbacks == 1);
        assert(!observation_reads && !sends && !restarts);
        if (picker == RESTORE_PENDING) assert(strstr(msg, "finish recovery"));
        return result;
    }
    assert(save_promotions == uses_exchange() && save_rollbacks == (request == SAVE_JOURNAL_ERROR || request >= NATIVE_REFUSED));
    if (request >= NATIVE_REFUSED) {
        assert(strstr(msg,"0x00001234"));
        assert(strstr(msg,request == NATIVE_PENDING ? "recovery is pending" : "Donor restored"));
    }
    assert(reached_launch == (request != SAVE_JOURNAL_ERROR));
    return result;
}
static int launch(const char *dir, enum Request mode) {
    Browser state = {.layered_work={.launch_focus=next,.self="BreRun"}};
    assert(strlen(dir) < sizeof state.cache_dir);
    strcpy(state.cache_dir, dir);
    Browser *b = &state;
    LayeredWork *work = &b->layered_work;
    Session session = {.sibling_parts=split!=UNSPLIT, .folder="Games/Split",
        .id=UINT64_C(0x0400486024dec000), .metadata={UINT64_C(26251385180),13}}, *l = &session;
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
    expect(dir,(mode == REFUSED || mode == SAVE_JOURNAL_ERROR || mode >= NATIVE_REFUSED) ? &previous : &next);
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
static void recent_history(void) {
    assert(!mkdir("recent",0700));
    struct Legacy { char magic[8]; uint64_t rev; IzLibraryFocus focus; uint32_t sum; };
    struct Legacy old={{0},1,previous,UINT32_C(2166136261)};
    memcpy(old.magic,"BREFC002",8);
    for (size_t i=0;i<offsetof(struct Legacy,sum);i++)
        old.sum=(old.sum^((unsigned char *)&old)[i])*UINT32_C(16777619);
    FILE *file=fopen("recent/focus.1","wb");
    assert(file && fwrite(&old,sizeof old,1,file)==1 && !fclose(file));
    IzLibraryFocus current={0};
    BrRecent recent={0};
    assert(iz_library_focus_history("recent",&current,&recent));
    assert(recent.keys[0]==br_recent_key(previous.path,0) && !recent.keys[1]);
    assert(iz_library_focus_write("recent",&next));
    uint64_t revision=iz_library_focus_write("recent",&alternate);
    assert(revision);
    iz_library_focus_cancel("recent",revision,&alternate);
    assert(iz_library_focus_history("recent",&current,&recent));
    assert(recent.keys[0]==br_recent_key(next.path,0) && recent.keys[1]==br_recent_key(previous.path,0) && !recent.keys[2]);
    IzLibraryFocus single={"Games/Multi.xci",10,0};
    for (unsigned i=1;i<=BR_RECENT_CAPACITY+2;i++) {
        single.member=i;
        assert(iz_library_focus_write("recent",&single));
    }
    single.member=7;
    assert(iz_library_focus_write("recent",&single));
    assert(!iz_library_focus_write("recent",&single));
    assert(iz_library_focus_history("recent",&current,&recent));
    assert(recent.keys[0]==br_recent_key(single.path,7));
    assert(recent.keys[1]==br_recent_key(single.path,BR_RECENT_CAPACITY+2));
    assert(recent.keys[BR_RECENT_CAPACITY-1]==br_recent_key(single.path,3));
    for (unsigned i=1;i<BR_RECENT_CAPACITY;i++) assert(recent.keys[0]!=recent.keys[i]);
    puts("PASS recent attempts, v2 focus migration, canceled request, multi-game XCI and bounded deduplication");
}

int main(void) {
    recent_history();
    setup("split");
    for (split = DONOR_PENDING; split <= STAGE_OK; ++split) {
        preparations = stages = sends = restarts = 0;
        const bool ok = split == STAGE_OK;
        assert(launch("split", NATIVE_SD) == (ok ? 0 : -1));
        assert(stages == (split >= STAGE_FAILED) && preparations == ok && sends == ok && !restarts);
        expect("split", ok ? &next : &previous);
    }
    split = UNSPLIT;
    stages = 0;
    normal("native-sd",NATIVE_SD,0,1,0);
    normal("native-same-host",NATIVE_SAME_HOST,0,1,0);
    normal("native-same-refused",NATIVE_SAME_REFUSED,-1,1,0);
    normal("edition-same-host",EDITION_SAME_HOST,0,0,1);
    normal("edition-restart-fallback",EDITION_RESTART_FALLBACK,0,1,1);
    normal("native-swap",NATIVE_SWAP,0,1,0);
    normal("native-refused",NATIVE_REFUSED,-1,1,0);
    normal("native-pending",NATIVE_PENDING,-1,1,0);
    for (policy = 0; policy < 4; ++policy) {
        char path[40];
        snprintf(path,sizeof path,"policy-%u",policy);
        normal(path,NATIVE_SD,0,1,0);
        for (picker = CANCEL; picker <= RESTORE_PENDING; ++picker) {
            snprintf(path,sizeof path,"cancel-%u-%u",policy,picker);
            setup(path);
            sends = restarts = 0;
            assert(launch(path,policy%2 ? NATIVE_SWAP : NATIVE_SD) == (picker == CANCEL ? 7 : -1));
            expect(path,&previous);
        }
        picker = SELECT;
    }
    puts("Switch 2: one fresh user for all donor policies, same or different host, direct SD, exchange, cancellation and refusal rollback passed.");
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
    assert(!stages);
    return 0;
}
