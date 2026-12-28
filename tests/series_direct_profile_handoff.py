"""Verify the actual direct queue and boot paths with a simulated homebrew reload."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
boot = (repo / "src/boot.c").read_text()


def function(signature):
    start = boot.index(signature)
    return boot[start:boot.index("\n}", start) + 2] + "\n"


code = r'''
#include <assert.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include "boot.h"
#include "direct_room.h"
#include "shortcut_catalog.h"

typedef int Result;
#define INVALID_HANDLE 0
#define R_FAILED(rc) ((rc) != 0)
#define main reload_brerun
static const uint64_t game_id = UINT64_C(0x0400486024dec000);
static const uint64_t selected[2] = {UINT64_C(0x1234), UINT64_C(0xff001234abcd5678)};
static uint64_t host_id = UINT64_C(0x0400000000010000);
uint64_t iz_requested_profile[2], iz_game_title_id;
char iz_save_dir[512];
static unsigned markers;
bool br_dav_mark_direct(const char *self, uint64_t title, unsigned slot) {
    assert(self && title==game_id && slot==3);
    ++markers;
    return false; // Disabled or unavailable WebDAV must not block Direct.
}
static unsigned queued, verified, prepared, started, returned, logged;
static bool too_large;
static bool usb_launch, expected_profile, valid_account = true, can_queue = true, loader_present = true;
static Result queue_result;
static char next_path[512], next_args[2048];

static bool br_library_extra_load(const char *self) { assert(self); return true; }
static bool envHasNextLoad(void) { return can_queue; }
static unsigned smEncodeName(const char *name) { assert(!strcmp(name, "ldr:ro")); return 1; }
static unsigned smGetServiceOverride(unsigned name) { assert(name); return loader_present; }
static Result envSetNextLoad(const char *path, const char *args) {
    assert(strlen(path) < sizeof next_path && strlen(args) < sizeof next_args);
    ++queued;
    strcpy(next_path, path);
    strcpy(next_args, args);
    return queue_result;
}
static bool fsdevGetDeviceFileSystem(const char *name) { return !strcmp(name, "sdmc"); }
static Result fsdevMountSdmc(void) { assert(0); return 1; }
static uint64_t lfs_host_title(void) { return host_id; }
unsigned iz_game_room(const char *self, uint64_t title) { assert(self && title == game_id); return 384; }
static unsigned auto_budget = 128;
bool iz_game_data_path(const char *self, uint64_t title, char *dir, size_t cap) {
    (void)self; (void)title;
    if (cap<2) return false;
    strcpy(dir,"."); return true;
}
unsigned iz_game_exefs_budget(const char *self, uint64_t title) { assert(self && title==game_id); return auto_budget; }
bool iz_direct_memory_settings(const char *self, uint64_t title, unsigned *manual, IzLearnedMemory *learned) {
    assert(self && title==game_id);
    *manual=0; *learned=(IzLearnedMemory){0};
    return true;
}
bool iz_probe_nup(const char *path, NupPreview *preview) { (void)path; (void)preview; assert(0); return false; }
void iz_restore_host_heap(void) {}
bool iz_confirm_launch_profile(const uint64_t profile[2]) {
    assert(!memcmp(profile, selected, sizeof selected));
    ++verified;
    return valid_account;
}
static bool prepare_game(const char *self, IzLaunchError *report) {
    assert(self && !strcmp(report->path, usb_launch ? "usb:/0400486024dec000/Games/Zelda.nup.001" :
                           "sdmc:/Games/Zelda Collection"));
    if (expected_profile) assert(!memcmp(iz_requested_profile, selected, sizeof selected));
    else assert(!iz_requested_profile[0] && !iz_requested_profile[1]);
    ++prepared;
    iz_game_title_id=game_id;
    strcpy(iz_save_dir,"/switch/nx2-brerun/contents/0400486024dec000/saves/direct/slot-3");
    if(report->room_fitted) assert(report->room_auto && !auto_budget);
    if (too_large) {
        report->room = auto_budget ? IZ_ROOM_DEFAULT_MIB : report->room_fitted ? 264 : 272;
        report->reason = "Mapping does not fit";
        report->title = game_id;
        report->exefs = (IzExefsFailure){IZ_EXEFS_CHECK_TOTAL, (260u << 20) + 1, 216u << 20};
        return false;
    }
    return true;
}
static void close_external_input(void) {}
int nx2_game_main(int argc, char **argv) {
    if (expected_profile) assert(!argc && !argv);
    else assert(argc == 3 && !strcmp(argv[2], "room=384"));
    memset(iz_requested_profile, 0, sizeof iz_requested_profile);
    ++started;
    assert(markers==started);
    return 0;
}
void iz_log_launch_error(const char *self, IzLaunchError *report) {
    assert(self && report->reason && !strstr(report->reason, "ff001234abcd5678"));
    ++logged;
}
bool iz_shortcut_id(const char *id) {
    return strlen(id) == 32 && strspn(id, "0123456789abcdef") == 32;
}
int iz_browser(const char *self, const IzLaunchError *report, const char *shortcut_id) {
    if (shortcut_id) {
        assert(self && !report && (!strcmp(shortcut_id, "0123456789abcdef0123456789abcdef") ||
            !strcmp(shortcut_id, BR_HB_REQUEST "0123456789abcdef0123456789abcdef")));
        return 0;
    }
    assert(self && report && report->reason && !iz_requested_profile[0] && !iz_requested_profile[1]);
    ++returned;
    return 0;
}
'''
for name in ("static int digit(", "bool iz_decode_path(", "static bool decode_launch_profile(",
             "static bool queue_game_room(", "bool iz_queue_game(", "int main(int argc, char **argv) {"):
    code += function(name)

code += r'''
#undef main

int main(void) {
    char *shortcut[] = {"sdmc:/switch/nx2-brerun/nx2-brerun.nro",
                        IZ_SHORTCUT_ARGUMENT "0123456789abcdef0123456789abcdef", NULL};
    assert(!reload_brerun(2, shortcut) && !prepared && !started && !logged);
    char *hb[]={shortcut[0],IZ_SHORTCUT_ARGUMENT BR_HB_REQUEST "0123456789abcdef0123456789abcdef",NULL};
    assert(!reload_brerun(2,hb) && !prepared && !started && !logged);
    const char *game = "sdmc:/Games/Zelda Collection";
    char *layouts[] = {"sdmc:/iz2s/modules/nx2-brerun/launcher.nro", "sdmc:/switch/nx2-brerun/nx2-brerun.nro"};
    for (unsigned i = 0; i < 2; ++i) {
        IzLaunchError error = {0};
        assert(iz_queue_game(layouts[i], game, game_id, selected, &error));
        assert(!strcmp(next_path, layouts[i]));
        char *path = strstr(next_args, "--nup=");
        assert(path && !strncmp(next_args + 1, layouts[i], strlen(layouts[i])));
        char *room = strchr(path, ' ');
        assert(room);
        *room++ = 0;
        char *profile = strchr(room, ' ');
        assert(profile);
        *profile++ = 0;
        assert(!strcmp(room, "room=384"));
        assert(!strcmp(profile, "--profile=0000000000001234ff001234abcd5678"));
        char *args[] = {layouts[i], path, room, profile, NULL};
        expected_profile = true;
        assert(!reload_brerun(4, args));
        assert(verified == i + 1 && prepared == i + 1 && started == i + 1);
    }

    IzLaunchError error = {0};
    assert(iz_queue_game(layouts[0], game, game_id, NULL, &error));
    assert(!strstr(next_args, "--profile="));
    char *path = strstr(next_args, "--nup=");
    char *room = strchr(path, ' ');
    *room++ = 0;
    char *args[] = {layouts[0], path, room, "--profile=0000000000001234ff001234abcd5678", "extra", NULL};
    expected_profile = false;
    assert(!reload_brerun(3, args));
    assert(verified == 2 && prepared == 3 && started == 3 && queued == 3);
    valid_account = false;
    assert(!reload_brerun(4, args));
    assert(verified == 3 && markers == 3 && started == 3 && returned == 1 && logged == 1);
    valid_account = true;
    host_id = UINT64_C(0x0100000000010000);
    assert(!reload_brerun(4, args));
    assert(verified == 3 && prepared == 3 && started == 3 && returned == 2);
    host_id = UINT64_C(0x0400000000010000);
    assert(!reload_brerun(5, args));
    assert(verified == 3 && started == 3 && returned == 3);
    for (unsigned i = 0; i < 4; ++i) {
        char *invalid[] = {"--profile=", "--profile=0000000000001234ff001234abcd567",
            "--profile=00000000000000000000000000000000", "--profile=0000000000001234ff001234abcd567Z"};
        args[3] = invalid[i];
        assert(!reload_brerun(4, args));
        assert(verified == 3 && started == 3 && returned == 4 + i);
    }

    char long_nro[513];
    memcpy(long_nro, "sdmc:/", 6);
    memset(long_nro + 6, 'n', sizeof long_nro - 7);
    long_nro[sizeof long_nro - 1] = 0;
    assert(!iz_queue_game(long_nro, game, game_id, selected, &error) && queued == 3);
    can_queue = false;
    assert(!iz_queue_game(layouts[0], game, game_id, selected, &error) && queued == 3);
    can_queue = true;
    loader_present = false;
    assert(!iz_queue_game(layouts[0], game, game_id, selected, &error) && queued == 3);
    loader_present = true;
    queue_result = 23;
    assert(!iz_queue_game(layouts[0], game, game_id, selected, &error) && queued == 4 && error.result == 23);
    usb_launch = true;
    can_queue = loader_present = true;
    queue_result = 0;
    const char *usb = "usb:/0400486024dec000/Games/Zelda.nup.001";
    assert(iz_queue_game(layouts[0], usb, game_id, NULL, &error));
    char *usb_path = strstr(next_args, "--nup=");
    char *usb_room = strchr(usb_path, ' ');
    *usb_room++ = 0;
    char *usb_args[] = {layouts[0], usb_path, usb_room, NULL};
    host_id = UINT64_C(0x0400000000010000);
    unsigned previous_starts = started;
    assert(!reload_brerun(3, usb_args) && started == previous_starts + 1);
    unsigned old_returned = returned, old_prepared = prepared;
    char *bad_shortcut[] = {layouts[0], "--brerun-shortcut-v2=1234", NULL};
    assert(!reload_brerun(2, bad_shortcut) && returned == ++old_returned);
    bad_shortcut[1] = IZ_SHORTCUT_ARGUMENT "../game.nup";
    assert(!reload_brerun(2, bad_shortcut) && returned == ++old_returned);
    char *extra_arg[] = {layouts[0], shortcut[1], "--nup=deadbeef", NULL};
    assert(!reload_brerun(3, extra_arg) && returned == ++old_returned);
    assert(prepared == old_prepared);
    IzLaunchError limited = {.room = 384, .exefs = {IZ_EXEFS_CHECK_TOTAL, 300u << 20, 216u << 20}};
    assert(iz_auto_bss_room(&limited) == 468);
    limited.saved_budget = 128; assert(!iz_auto_bss_room(&limited));
    limited.saved_budget = 0; limited.room = 512; assert(!iz_auto_bss_room(&limited));
    limited.room = 384; limited.exefs.required = UINT64_MAX; assert(!iz_auto_bss_room(&limited));
    limited.exefs.required = 300u << 20; limited.exefs.check = IZ_EXEFS_CHECK_FILE; assert(!iz_auto_bss_room(&limited));
    limited.exefs.check = IZ_EXEFS_CHECK_WORKSPACE;
    assert(iz_auto_bss_room(&limited) == 468);
    limited.saved_budget = 96; assert(!iz_auto_bss_room(&limited));
    limited.saved_budget = 0; limited.room = 468; assert(!iz_auto_bss_room(&limited));
    too_large = expected_profile = true;
    char original[1100]; strcpy(original, usb_path);
    char *retry[] = {layouts[0], original, "room=384", "--profile=0000000000001234ff001234abcd5678", NULL};
    unsigned requests = queued;
    assert(!reload_brerun(4, retry) && queued == requests + 1);
    assert(strstr(next_args, " room=430 --profile=0000000000001234ff001234abcd5678"));
    retry[2] = "room=430";
    assert(!reload_brerun(4, retry) && queued == requests + 1 && returned == old_returned + 1);
    auto_budget = 0; usb_launch = false;
    assert(iz_queue_game(layouts[0],game,game_id,selected,&error));
    assert(strstr(next_args," room=auto272 --profile=0000000000001234ff001234abcd5678"));
    assert(iz_queue_game(layouts[0],"usb:/a.nup",game_id,selected,&error) && strstr(next_args," room=auto272 "));
    assert(iz_queue_game(layouts[0],"pc:/a.nup",game_id,selected,&error) && strstr(next_args," room=auto272 "));
    assert(iz_queue_game(layouts[0],game,game_id,selected,&error));
    strcpy(original,strstr(next_args,"--nup=")); *strchr(original,' ')=0;
    retry[2]="room=auto272"; requests=queued;
    assert(!reload_brerun(4,retry) && queued==requests+1);
    assert(strstr(next_args," room=430 --profile=0000000000001234ff001234abcd5678"));
    BrRun prior = {.host=host_id, .title=game_id, .state=BR_RUN_CHECKPOINT, .seconds=14,
                   .samples=600, .timing=18, .read_bytes=1000, .room_hint=IZ_ROOM_FIT|272};
    // One intact checkpoint can also mean the newest write was interrupted.
    assert(br_run_save(".",&prior));
    assert(iz_queue_game(layouts[0],game,game_id,selected,&error));
    assert(strstr(next_args," room=auto272 --profile="));
    assert(br_run_save(".",&prior));
    assert(iz_queue_game(layouts[0],game,game_id,selected,&error));
    assert(strstr(next_args," room=fit264 --profile=0000000000001234ff001234abcd5678"));
    strcpy(original,strstr(next_args,"--nup=")); *strchr(original,' ')=0;
    retry[2]="room=fit264"; requests=queued;
    assert(!reload_brerun(4,retry) && queued==requests+1);
    assert(strstr(next_args," room=430 --profile=0000000000001234ff001234abcd5678"));
    retry[2]="room=430";
    assert(!reload_brerun(4,retry) && queued==requests+1);
    host_id++;
    assert(iz_queue_game(layouts[0],game,game_id,selected,&error));
    assert(strstr(next_args," room=auto272 --profile="));
    printf("PASS measured launch through boot, one recovery, same profile, changed host\n");
    puts("Direct profile and public shortcut boot routing passed for valid, invalid and unsupported launches.");
}
'''

with tempfile.TemporaryDirectory(prefix="brerun-profile-handoff-") as work:
    source, executable = Path(work) / "check.c", Path(work) / "check"
    source.write_text(code)
    subprocess.run(["cc", "-std=gnu17", "-Wall", "-Wextra", "-Werror", "-Isrc", source, "-o", executable],
                   cwd=repo, check=True)
    subprocess.run([executable], cwd=work, check=True)
