"""Check live host identity at confirmation, commit, and launch handoff for both SD layouts."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
reader = (ROOT / "src/layered/upstream/lfs_run.c").read_text()
browser = (ROOT / "src/browser.c").read_text()
status = reader[reader.index("enum { RO_GET_HOMEBREW_SESSION"):reader.index("// ---------------------------------------------------------------- BreRun")]
start = reader.index("static bool sd_layered_ready(")
ready = reader[start:reader.index("\n}\n", start) + 2]
gpu_start = reader.index("static bool launch_host_ready(")
gpu_ready = reader[gpu_start:reader.index("\n}\n", gpu_start) + 2]
checks = reader[reader.index("    if (s.sdsaves && !sd_layered_ready("):reader.index("    reached_launch = true;")]
session = (ROOT / "src/layered/session.c").read_text()
request = session[session.index("static void find_launch_slots("):session.index("static const char save_folder_error")]
controls = browser[browser.index("static IzPathHost observe_paths_setting("):browser.index("static void update_global_settings(")]

PREAMBLE = r'''
#include "layered/session.h"
#include "layered/save_slot.h"
#include <sys/stat.h>
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
typedef uint64_t u64;
typedef unsigned u32, Result, Handle;
typedef struct {
    int own_handle;
} Service;
enum { INVALID_HANDLE = 0 };
#define R_SUCCEEDED(r) (!(r))
#define R_FAILED(r) (!!(r))
static bool missing;
static u64 pid;
static u32 protocol, init, phase, layer_result;
static Result status_error, layer_error;
static Handle smGetServiceOverride(const char *s) {
    (void)s;
    return !missing;
}
static const char *smEncodeName(const char *s) {
    return s;
}
static void serviceCreate(Service *s, Handle h) {
    s->own_handle = !!h;
}
static void serviceClose(Service *s) {
    (void)s;
}
#define serviceDispatchIn(ro, cmd, ourpid, ...) ((void)(ro), (void)(cmd), (void)(ourpid), hen_handle = 2, 0u)
#define serviceDispatchOut(session, cmd, out) fake_reply((cmd), &(out))
static Result fake_reply(unsigned cmd, void *out) {
    if (cmd == 0) {
        struct {
            u64 pid;
            u32 protocol, result;
        } reply = {pid, protocol, init};
        memcpy(out, &reply, sizeof reply);
        return status_error;
    }
    struct {
        u32 phase, result;
        u64 detail;
    } reply = {phase, layer_result, 777};
    memcpy(out, &reply, sizeof reply);
    return layer_error;
}
'''

SETTINGS = r'''
enum { GLOBAL_LANGUAGE, DIALOG_GLOBAL_SETTINGS };
uint64_t iz_layered_slot_size(const char *slot) {
    (void)slot;
    return 0;
}
typedef struct {
    IzLayeredSession layered;
    IzPathHost draft_paths_host;
    const char *folder_error;
    bool folder_changed;
    bool session_paths, draft_paths, known_paths_file, paths_host_unavailable;
    int global_settings, original_global_settings, global_setting, global_top, dialog;
    char note[200];
} Browser;
static const char *ui_label(const char *text) {
    return text;
}
static void notice(Browser *b, const char *s) {
    snprintf(b->note, sizeof b->note, "%s", s);
}
static int iz_load_library_settings(void) {
    return 0;
}
static bool known_external_romfs_file(const char *p) {
    return !access(p, R_OK);
}
'''

HANDOFF = r'''
static unsigned rollbacks;
static int rollback_result;
static bool external_pair_valid = true;
static int iz_external_image_check(IzPathHost *grant) {
    return !(external_pair_valid && iz_path_observe(grant).confirmed_paths);
}
static int br_lfs_put_back(bool rollback) {
    assert(rollback);
    ++rollbacks;
    return rollback_result;
}
static bool check_handoff(LfsGame *g, bool configured, bool sd_saves, char *msg, size_t size) {
    struct {
        bool sdsaves;
        bool ini_fingerprint;
    } s = {sd_saves, configured};
'''

CASES = r'''
    return true;
end:
    return false;
}
static void check(bool candidate) {
    Browser b = {0};
    pid = 50;
    protocol = 13;
    phase = PHASE_READY;
    open_global_settings(&b);
    assert(b.known_paths_file == candidate && !b.session_paths && !b.draft_paths);
    toggle_paths_setting(&b);
    assert(b.draft_paths && !b.layered.paths_grant.pid);
    pid = 51;
    save_paths_setting(&b);
    assert(!b.session_paths && !b.layered.paths_grant.pid && b.note[0]);
    toggle_paths_setting(&b);
    save_paths_setting(&b);
    assert(b.session_paths && b.layered.paths_grant.pid == 51 && b.layered.support.confirmed_paths);
    LfsSupport live = iz_path_observe(&b.layered.paths_grant);
    assert(live.confirmed_paths);
    const char *root = candidate ? IZ2S_APP_ROOT : KAIHEN_APP_ROOT;
    snprintf(b.layered.data, sizeof b.layered.data, "%s/game", root);
    b.layered.settings.slot = 3;
    b.layered.settings.whole = true;
    LfsGame route = make_request(&b.layered);
    assert(route.confirmed_paths && !route.standard_whole && route.whole);
    char expected_slot[192];
    snprintf(expected_slot, sizeof expected_slot, "%s/game/saves/slot-3", root);
    assert(!strcmp(route.saves, expected_slot));
    protocol = 14;
    b.layered.settings.gpu_mib = 192;
    route = make_request(&b.layered);
    assert(route.gpu_mib == 192 && route.native_resources && route.launch_host.pid == pid && route.launch_host.protocol == 14);
    assert(!route.confirmed_paths && route.standard_whole && route.whole && !b.layered.paths_grant.pid);
    protocol = 13;
    route = make_request(&b.layered);
    assert(!route.confirmed_paths && !route.standard_whole && !route.native_resources);
    protocol = 14;
    open_global_settings(&b);
    assert(!b.draft_paths && !b.session_paths && !b.layered.paths_grant.pid);
    toggle_paths_setting(&b);
    save_paths_setting(&b);
    for (int failure = 0; failure < 7; failure++) {
        switch (failure) {
        case 0:
            missing = true;
            break;
        case 1:
            status_error = 1;
            break;
        case 2:
            layer_error = 1;
            break;
        case 3:
            phase = PHASE_DISABLED;
            break;
        case 4:
            init = 1;
            break;
        case 5:
            layer_result = 1;
            break;
        default:
            pid = 0;
        }
        live = iz_path_observe(&b.layered.paths_grant);
        assert(!live.confirmed_paths && !b.layered.paths_grant.pid);
        open_global_settings(&b);
        toggle_paths_setting(&b);
        assert(!b.draft_paths && b.paths_host_unavailable);
        missing = false;
        status_error = layer_error = init = layer_result = 0;
        phase = PHASE_READY;
        pid = 51;
        open_global_settings(&b);
        assert(!b.draft_paths && !b.session_paths);
        toggle_paths_setting(&b);
        save_paths_setting(&b);
        assert(b.layered.paths_grant.pid == 51);
    }
    char message[200];
    LfsGame game = {.paths_grant = &b.layered.paths_grant, .launch_host = {pid, 14}};
    assert(check_handoff(&game, true, true, message, sizeof message) && rollbacks == 0);
    pid = 72;
    assert(!check_handoff(&game, true, true, message, sizeof message));
    assert(!strcmp(message, IZ_PATH_CONFIRMATION_LOST) && !b.layered.paths_grant.pid && rollbacks == 1);
    assert(!check_handoff(&game, false, false, message, sizeof message) && rollbacks == 2 && strstr(message, "restored"));
    game.launch_host.pid = pid;
    assert(check_handoff(&game, false, false, message, sizeof message) && rollbacks == 2);
    open_global_settings(&b);
    toggle_paths_setting(&b);
    save_paths_setting(&b);
    assert(b.layered.paths_grant.pid == 72);
    game.gpu_mib=192;
    assert(check_handoff(&game,false,false,message,sizeof message));
    ++pid;
    assert(!check_handoff(&game,false,false,message,sizeof message) && rollbacks == 3 && strstr(message,"restored"));
    rollback_result=-1;
    assert(!check_handoff(&game,false,false,message,sizeof message) && rollbacks == 4 && strstr(message,"finish recovery"));
    rollback_result=0; --pid;
    IzExternalGame external = {0};
    game.gpu_mib=0;
    game.external=&external;
    assert(check_handoff(&game,true,false,message,sizeof message));
    external_pair_valid=false;
    assert(!check_handoff(&game,true,false,message,sizeof message) && rollbacks==5 && strstr(message,"restored"));
    rollback_result=-1;
    assert(!check_handoff(&game,true,false,message,sizeof message) && rollbacks==6 && strstr(message,"finish recovery"));
    external_pair_valid=true;
    rollback_result=0;
    toggle_paths_setting(&b);
    save_paths_setting(&b);
    assert(!b.layered.paths_grant.pid);
}

int main(int argc, char **argv) {
    assert(argc == 2);
    check(!strcmp(argv[1], "candidate"));
}
'''


with tempfile.TemporaryDirectory() as work:
    place = Path(work)
    code = place / "test.c"
    exe = place / "test"
    code.write_text(PREAMBLE + status + ready + gpu_ready + SETTINGS + controls + request + HANDOFF + checks + CASES)
    for folder in ("nx2-brerun", "nx2-brerun-test"):
        flags = ["-DIZ_BRERUN_TEST_INSTALL"] if folder.endswith("-test") else []
        subprocess.run(["cc", "-std=gnu17", "-Wall", "-Wextra", "-Werror", "-Isrc", *flags, code,
                        "src/layered/save_slot.c", "src/settings.c", "-ffunction-sections",
                        "-fdata-sections", "-Wl,--gc-sections", "-o", exe],
                       cwd=ROOT, check=True)
        for install in ("kaiHEN", "IZ2S"):
            card = place / folder / install
            (card / "sdmc:/switch" / folder).mkdir(parents=True)
            if install == "IZ2S":
                (card / "sdmc:/iz2s/modules" / folder).mkdir(parents=True)
                (card / "sdmc:/iz2s/iz2sciv-sd-manifest.json").write_text('{"format":"iz2sciv.sd.v1"}')
                payload = card / "sdmc:/kaihen/bin/hen/main"
                payload.parent.mkdir(parents=True)
                payload.write_text("fixture candidate")
            subprocess.run([exe, "candidate" if install == "IZ2S" else "plain"], cwd=card, check=True)
print("Host consent, loss at handoff and transitions to standard whole RomFS passed for both editions and layouts.")
