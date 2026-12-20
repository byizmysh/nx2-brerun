"""Verify that the archive retry uses the reported folder only after confirmation."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
session = (root / "src/layered/session.c").read_text()
unpack = session.split("void iz_layered_begin_unpack(", 1)[1].split("static bool update_copy_estimate", 1)[0]
input_code = (root / "src/layered/input.inc").read_text()
assert "if (result == IZ_LFS_ARCHIVE_RECOVERY) iz_layered_show(l, IZ_LFS_ARCHIVE_RECOVERY);" in input_code
confirmation = input_code.split("case IZ_LFS_ARCHIVE_RECOVERY:", 1)[1].split("case ", 1)[0]
assert "if (accept)" in confirmation and "iz_layered_begin_unpack(l, self);" in confirmation
session_header = (root / "src/layered/session.h").read_text()
launch_only = session_header.split("static inline bool iz_layered_launch_only(", 1)[1].split("\n}\n", 1)[0]
launch_only = "static inline bool iz_layered_launch_only(" + launch_only + "\n}\n"
handler = input_code.split("static bool update_layered(", 1)[1]
handler = "static bool update_layered(" + handler.split("    if (l->screen == IZ_LFS_RETURN_SELECT", 1)[0]

source = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "external_source.h"

#define IZ_SHARED_DATA "sdmc:/nx2"
#define GAME_ROOT IZ_SHARED_DATA "/games"
#define IZ_HAS_SWITCH1 1
#define IZ_SWITCH_STAGE_ROOT IZ_SHARED_DATA "/native-switch"
enum { IZ_LFS_EXTRACT, IZ_LFS_EXTRACTING, IZ_LFS_ARCHIVE_RECOVERY, IZ_LFS_MESSAGE, IZ_LFS_SETTINGS,
       IZ_LFS_CONFIRM_COPY, IZ_LFS_GAME_ERROR, IZ_LFS_MODZIP, HidNpadButton_B = 16, HidNpadButton_Y = 32 };
typedef unsigned IzLayeredScreen;
typedef struct { int unused; } IzCopyEstimate;
typedef struct { bool cancelled, finished; char error[384], recovery[512], stage[128]; } IzLayeredProgress;
typedef struct { unsigned screen; } IzLayeredPage;
typedef struct { char folder[64]; uint64_t bytes; } IzSwitchCopy;
typedef struct {
    bool cancel_unpack, nsz, nsz_importing, direct_import, prepared_switch1, prepared_switch2, replace_confirmed, replace_previous, settings_only, pick_after_measure;
    unsigned screen, history_count;
    IzLayeredPage history[8];
    IzExternalGame external;
    uint64_t id, archive_title, import_bytes;
    char data[256], path[512], keys[512], folder[256], message[640], archive_unfinished[512];
    uint64_t fresh_image;
    char nsz_cache[512], nsz_target[256], name[128];
    uint64_t unpack_bytes;
    IzSwitchCopy previous_copy;
    IzLayeredProgress extraction;
    IzCopyEstimate copy_estimate;
} IzLayeredSession;
typedef struct { IzLayeredSession layered; bool transfer_refresh; int layered_parent,dialog; } Browser;
enum { DIALOG_ARCHIVES=51 };
static int prepare_calls;
static void archive_prepare_next(Browser *b,const char *s){assert(b && s); ++prepare_calls;}
typedef uint64_t u64;
static unsigned starts, continues, launches, outcome, switch_starts, switch_retries;
static bool worker_cancelled;
static const char *notification;
static void open_mod_upload(Browser *b) { (void)b; assert(false); }
static void notice(Browser *b, const char *s) { (void)b; notification = s; }
static const char expected[] = GAME_ROOT "/.unpacking-archive-fixture";
static bool ready_folder(const char *path) { return path[0] != 0; }
static void iz_layered_show(IzLayeredSession *l, unsigned screen) {
    l->history[l->history_count++].screen = l->screen;
    l->screen = screen;
}
static void iz_layered_back(IzLayeredSession *l) {
    assert(l->history_count);
    l->screen = l->history[--l->history_count].screen;
}
static void layered_back(Browser *b) { iz_layered_back(&b->layered); }
static void layered_launch_error(IzLayeredSession *l) { iz_layered_show(l, IZ_LFS_GAME_ERROR); }
static void layered_pick_donor(Browser *b, const char *self) { (void)b; (void)self; assert(false); }
static void layered_request_start(Browser *b, const char *self) {
    (void)self;
    assert(b->layered.screen == IZ_LFS_SETTINGS);
    ++launches;
}
static void appletSetAutoSleepDisabled(bool off) { assert(!off); }
static bool iz_layered_update_unpack(IzLayeredSession *l, const char *app, bool cancelled) {
    (void)app;
    l->extraction.finished = true;
    l->extraction.cancelled = cancelled && worker_cancelled;
    if (l->extraction.cancelled) strcpy(l->message, "Preparation cancelled.");
    l->screen = outcome;
    return true;
}
static void iz_layered_log_step(const IzLayeredSession *l, const char *app, const char *step, const char *message) {
    (void)l; (void)app; (void)step; (void)message;
}
static bool iz_layered_unpack(const char *source, const char *destination, const char *keys, uint64_t title,
                             char *error, size_t cap) {
    assert(!strcmp(source, "sdmc:/Games/example.nsp") && keys[0] && title == 0x10000);
    assert(!strcmp(destination, GAME_ROOT "/0000000000010000") && error && cap);
    ++starts;
    return true;
}
static bool iz_layered_recover_archive(const char *source, const char *destination, const char *keys, uint64_t title,
                                      const char *confirmed, char *error, size_t cap) {
    assert(!strcmp(confirmed, expected));
    ++continues;
    return iz_layered_unpack(source, destination, keys, title, error, cap);
}
static bool start_nsz_import(IzLayeredSession *l, bool measure) { (void)l; (void)measure; assert(false); return false; }
static bool iz_layered_stage_switch(const char *imported, const char *destination, uint64_t title, uint64_t romfs_size,
                                    const char *name, const char *replace, uint64_t reclaim, uint64_t fresh, char *error, size_t cap) {
    assert(!fresh);
    assert(!strcmp(imported, "sdmc:/Games/example.nsz.nxbrerun/game"));
    assert(!strcmp(destination, IZ_SWITCH_STAGE_ROOT "/copy") && title == 0x10000 && romfs_size == 7);
    assert(!strcmp(name, "Example") && !*replace && !reclaim && error && cap);
    ++switch_starts;
    return true;
}
static bool iz_layered_recover_switch(const char *imported, const char *destination, uint64_t title, uint64_t romfs_size,
                                      const char *name, const char *replace, uint64_t reclaim, const char *confirmed,
                                      char *error, size_t cap) {
    assert(!strcmp(confirmed, IZ_SWITCH_STAGE_ROOT "/.nsz-preparing-123"));
    ++switch_retries;
    return iz_layered_stage_switch(imported, destination, title, romfs_size, name, replace, reclaim, 0, error, cap);
}
static void read_extraction(IzLayeredSession *l, const char *app) { (void)l; (void)app; }
static void read_nsz(IzLayeredSession *l, const char *app) { (void)l; (void)app; }
static void iz_layered_preview(IzLayeredSession *l) { (void)l; }
''' + "void iz_layered_begin_unpack(" + unpack + launch_only + handler + r'''
    (void)launch;
    return false;
}

static void reopening(Browser *b, bool settings_only) {
    *b = (Browser){.layered = {.screen = IZ_LFS_EXTRACTING, .settings_only = settings_only,
        .history_count = 3, .history = {{IZ_LFS_SETTINGS}, {IZ_LFS_EXTRACT}, {IZ_LFS_ARCHIVE_RECOVERY}}}};
}

int main(void) {
    IzLayeredSession l = {.screen = IZ_LFS_EXTRACT, .id = 0x10000, .archive_title = 0x10000,
        .path = "sdmc:/Games/example.nsp", .keys = "sdmc:/switch/prod.keys", .data = "sdmc:/nx2/game"};
    iz_layered_begin_unpack(&l, "self");
    assert(starts == 1 && !continues && l.screen == IZ_LFS_EXTRACTING);
    strcpy(l.extraction.recovery, expected);
    strcpy(l.extraction.error, "This archive has an unfinished preparation.");
    finish_unpack(&l, "self");
    assert(starts == 1 && !continues && l.screen == IZ_LFS_ARCHIVE_RECOVERY);
    assert(!strcmp(l.archive_unfinished, expected));
    iz_layered_begin_unpack(&l, "self");
    assert(starts == 2 && continues == 1 && l.screen == IZ_LFS_EXTRACTING);

    l = (IzLayeredSession){.screen = IZ_LFS_EXTRACT, .id = 0x10000, .nsz = true, .unpack_bytes = 7,
        .nsz_cache = "sdmc:/Games/example.nsz.nxbrerun/game", .nsz_target = IZ_SWITCH_STAGE_ROOT "/copy", .name = "Example"};
    iz_layered_begin_unpack(&l, "self");
    assert(switch_starts == 1 && !switch_retries && l.screen == IZ_LFS_EXTRACTING);
    strcpy(l.extraction.recovery, IZ_SWITCH_STAGE_ROOT "/.nsz-preparing-123");
    finish_unpack(&l, "self");
    assert(l.screen == IZ_LFS_ARCHIVE_RECOVERY && switch_starts == 1 && !switch_retries);
    iz_layered_begin_unpack(&l, "self");
    assert(switch_starts == 2 && switch_retries == 1 && l.screen == IZ_LFS_EXTRACTING);

    Browser b;
    outcome = IZ_LFS_SETTINGS;
    reopening(&b, true);
    assert(update_layered(&b, "self", 0));
    assert(b.layered.screen == IZ_LFS_SETTINGS && !b.layered.history_count && !launches && b.transfer_refresh);

    reopening(&b, false);
    assert(update_layered(&b, "self", 0));
    assert(b.layered.screen == IZ_LFS_SETTINGS && !b.layered.history_count && launches == 1);

    reopening(&b,true);
    b.layered_parent=DIALOG_ARCHIVES;
    assert(update_layered(&b,"self",0));
    assert(prepare_calls==1 && launches==1 && b.layered.screen==IZ_LFS_SETTINGS);

    outcome = IZ_LFS_MESSAGE;
    reopening(&b, false);
    assert(update_layered(&b, "self", 0));
    assert(b.layered.screen == IZ_LFS_GAME_ERROR);
    iz_layered_back(&b.layered);
    assert(b.layered.screen == IZ_LFS_EXTRACT && b.layered.history_count == 1 && launches == 1);

    reopening(&b, false);
    assert(update_layered(&b, "self", HidNpadButton_B));
    assert(b.layered.screen == IZ_LFS_GAME_ERROR && launches == 1 && !notification);
    outcome = IZ_LFS_ARCHIVE_RECOVERY;
    reopening(&b, false);
    assert(update_layered(&b, "self", HidNpadButton_B));
    assert(b.layered.screen == IZ_LFS_ARCHIVE_RECOVERY && launches == 1 && !notification);
    outcome = IZ_LFS_SETTINGS;
    reopening(&b, false);
    assert(update_layered(&b, "self", HidNpadButton_B));
    assert(b.layered.screen == IZ_LFS_EXTRACT && launches == 1 && !strcmp(notification, "The prepared copy is ready."));
    outcome = IZ_LFS_MESSAGE;
    worker_cancelled = true;
    reopening(&b, false);
    assert(update_layered(&b, "self", HidNpadButton_B));
    assert(!strcmp(notification, "Preparation cancelled."));
    assert(b.layered.screen == IZ_LFS_EXTRACT && b.layered.history_count == 1 && launches == 1);
    reopening(&b,true);b.layered_parent=DIALOG_ARCHIVES;
    assert(update_layered(&b,"self",HidNpadButton_B));
    assert(b.dialog==DIALOG_ARCHIVES && prepare_calls==1 && launches==1);
    puts("Archive confirmation and completion routes passed for settings, launch, failure and cancellation.");
}
'''

with tempfile.TemporaryDirectory(prefix="brerun-archive-recovery-ui-") as directory:
    temp = Path(directory)
    script = temp / "test.c"
    script.write_text(source)
    runner = temp / "runner"
    subprocess.run(["cc", "-I", str(root / "src"), "-std=c11", "-Wall", "-Wextra", "-Werror", str(script), "-o", str(runner)], check=True)
    subprocess.run([str(runner)], check=True)
