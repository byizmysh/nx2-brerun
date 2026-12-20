"""Drive the real conflict-screen input and reader with blocked and failed SD calls."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
ui = (repo / 'src/layered/input.inc').read_text()
session = (repo / 'src/layered/session.c').read_text()


def section(source, first, last):
    start = source.index(first)
    return source[start:source.index(last, start)]


test = r'''
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

typedef int Result;
typedef struct { pthread_t id; void (*run)(void *); void *context; } Thread;
#define R_SUCCEEDED(rc) (!(rc))
#define R_FAILED(rc) ((rc) != 0)
static int fail_create;
static unsigned started, joined, closed;
static Result threadCreate(Thread *t, void (*run)(void *), void *context,
                           void *stack, size_t size, int prio, int core) {
    (void)stack; (void)size; (void)prio; (void)core;
    t->run = run;
    t->context = context;
    return fail_create;
}
static void *launch(void *arg) {
    Thread *t = arg;
    t->run(t->context);
    return NULL;
}
static Result threadStart(Thread *t) {
    ++started;
    return pthread_create(&t->id, NULL, launch, t);
}
static void threadWaitForExit(Thread *t) {
    ++joined;
    assert(!pthread_join(t->id, NULL));
}
static void threadClose(Thread *t) { (void)t; ++closed; }

#include "layered/modfiles_reader.h"
enum { DIALOG_ARCHIVES=733 };
#include "settings.h"

static atomic_bool blocked, hold, fail_directory;
static void sleep_short(void) { nanosleep(&(const struct timespec){.tv_nsec = 1000000}, NULL); }
DIR *__real_opendir(const char *path);
DIR *__wrap_opendir(const char *path) {
    if (strstr(path, "/mods/Slow/romfs")) {
        atomic_store(&blocked, true);
        while (atomic_load(&hold)) sleep_short();
    }
    if (atomic_load(&fail_directory) && strstr(path, "/mods/Translation/romfs")) {
        errno = EIO;
        return NULL;
    }
    return __real_opendir(path);
}

typedef uint64_t u64;
typedef enum { IZ_LFS_SETTINGS, IZ_LFS_CLEAN_CONFIRM, IZ_LFS_MODSETS, IZ_LFS_MODFILES,
               IZ_LFS_MESSAGE, IZ_LFS_GAME_ERROR, IZ_LFS_DONOR_ERROR } IzLayeredScreen;
typedef struct { IzLayeredScreen screen; int cursor; } IzLayeredPage;
typedef struct {
    IzLayeredScreen screen;
    int cursor;
    IzLayeredPage history[8];
    unsigned history_count;
    bool nsz, prepared_switch1, prepared_switch2, settings_only, home_catalog, mods_loaded;
    uint64_t fallback_donor;
    struct { uint64_t title; } external;
    char name[64], data[512];
} IzLayeredSession;
typedef struct {
    IzLayeredSession layered;
    ModFilesReader mod_files;
    struct { bool active; } layered_options;
    int dialog, layered_parent;
} Browser;
static void layered_end_clean(IzLayeredSession *l) { (void)l; }
static void iz_home_catalog_close(void) { assert(false); }
static void close_layered_options_editor(Browser *b) { (void)b; assert(false); }
#include "pages.inc"
static void layered_note(IzLayeredSession *l, const char *text) {
    assert(!strcmp(text, "Verified translation"));
    iz_layered_show(l, IZ_LFS_MESSAGE);
}
#include "save.inc"
#include "back.inc"

enum { HidNpadButton_A=1, HidNpadButton_B=2, HidNpadButton_X=4, HidNpadButton_Y=8,
       grid_up=16, grid_down=32 };
static bool input(Browser *b, u64 keys) {
    IzLayeredSession *l = &b->layered;
#include "close.inc"
#define start_layered_work(...) assert(false)
#include "open.inc"
#undef start_layered_work
    const bool accept = keys & HidNpadButton_A;
    switch (l->screen) {
#include "files.inc"
        default: break;
    }
    return keys != 0;
}

static void select_game(Browser *b, uint64_t id) {
    IzLayeredSession *l = &b->layered;
    assert(iz_title_data_path("sdmc:/switch/nx2-brerun/nx2-brerun.nro", id, "nsz-", "-layeredfs",
                             true, l->data, sizeof l->data));
    assert(iz_modsets_edit(l->data));
    l->screen = IZ_LFS_MODSETS;
    l->mods_loaded = true;
    l->history_count = 0;
    l->cursor = 0;
}
static void wait_loaded(ModFilesReader *reader) {
    for (unsigned i = 0; i < 2000 && !reader->result; ++i) {
        poll_modfiles_reader(reader);
        sleep_short();
    }
    assert(reader->result && !reader->active);
}

int main(void) {
    Browser b = {0};
    IzLayeredSession *l = &b.layered;
    ModFilesReader *r = &b.mod_files;
    select_game(&b, 0x0100000000001000);
    atomic_store(&hold, true);
    input(&b, HidNpadButton_X);
    assert(l->screen == IZ_LFS_MODFILES && r->pending && !r->result && !started);
    poll_modfiles_reader(r);
    for (unsigned i = 0; i < 2000 && !atomic_load(&blocked); ++i) sleep_short();
    assert(atomic_load(&blocked));
    input(&b, HidNpadButton_B);
    assert(l->screen == IZ_LFS_MODSETS && l->cursor == 0 && !r->result && atomic_load(&r->cancel) && !joined);

    select_game(&b, 0x0100000000002000);
    input(&b, HidNpadButton_X);
    assert(l->screen == IZ_LFS_MODFILES && r->pending && !r->result);
    assert(!poll_modfiles_reader(r) && started == 1 && !joined);
    assert(iz_modset_move(0, 1) == 1);
    atomic_store(&hold, false);
    wait_loaded(r);
    assert(started == 2 && joined == 2 && closed == 2);
    assert(!strcmp(iz_modfiles_profile(r->result), "Story"));
    assert(!strcmp(iz_modfiles_path(r->result, 0), "menu.bin"));
    assert(!strcmp(iz_modfiles_status(r->result, 0), "Active winner: Textures"));
    // The completed request used its own order. Keep the original row for Refresh.
    assert(iz_modset_move(1, -1) == 0);
    input(&b, grid_down);
    assert(l->cursor == 1);
    input(&b, HidNpadButton_A);
    assert(l->screen == IZ_LFS_MESSAGE);
    input(&b, HidNpadButton_B);
    assert(l->screen == IZ_LFS_MODFILES && l->cursor == 1 && r->result);

    atomic_store(&fail_directory, true);
    input(&b, HidNpadButton_X);
    assert(!r->result && l->cursor == 0);
    wait_loaded(r);
    assert(!iz_modfiles_count(r->result));
    assert(strstr(iz_modfiles_note(r->result), "Could not inspect every file in Translation"));
    atomic_store(&fail_directory, false);
    fail_create = ENOMEM;
    input(&b, HidNpadButton_X);
    assert(poll_modfiles_reader(r) && r->unavailable && !r->result);
    fail_create = 0;
    input(&b, HidNpadButton_X);
    wait_loaded(r);
    assert(iz_modfiles_count(r->result) == 2 && !strcmp(iz_modfiles_profile(r->result), "Story"));
    assert(!strcmp(iz_modfiles_status(r->result, 0), "Active winner: Textures"));
    assert(!strcmp(iz_modfiles_about(r->result), "Verified translation"));
    input(&b, HidNpadButton_B);
    assert(!r->result && !r->pending && l->screen == IZ_LFS_MODSETS);
    stop_modfiles_reader(r);
}
'''

with tempfile.TemporaryDirectory() as work:
    directory = Path(work)
    (directory/'test.c').write_text(test)
    (directory/'pages.inc').write_text(section(session, 'void iz_layered_show(', 'void iz_layered_choose_archive('))
    (directory/'save.inc').write_text(section(ui, 'static bool save_mod_edits(', 'static void layered_end_clean('))
    header = (repo/'src/layered/session.h').read_text()
    launch_only = section(header, 'static inline bool iz_layered_launch_only(', 'static inline unsigned iz_layered_method(')
    (directory/'back.inc').write_text(launch_only + section(ui, 'static void layered_back(', 'static void read_layered_donors('))
    (directory/'close.inc').write_text(section(ui, '    if ((keys & HidNpadButton_B) || ((l->screen == IZ_LFS_MESSAGE',
                                                '    if (layered_recovery_action('))
    (directory/'open.inc').write_text(section(ui, '    if (l->screen == IZ_LFS_MODSETS && (keys & HidNpadButton_X))',
                                               '    if ((keys & HidNpadButton_Y) && b->layered_entry'))
    (directory/'files.inc').write_text(section(ui, '        case IZ_LFS_MODFILES: {', '        case IZ_LFS_MODSETS:'))
    flags = ['-Wall', '-Wextra', '-Werror', '-ffunction-sections', '-fdata-sections', '-Isrc', '-I'+work]
    cc = [os.environ.get('CC', 'cc'), *shlex.split(os.environ.get('CFLAGS', ''))]
    cxx = [os.environ.get('CXX', 'c++'), *shlex.split(os.environ.get('CXXFLAGS', ''))]
    for source in (directory/'test.c', Path('src/settings.c')):
        subprocess.run([*cc, '-std=gnu17', *flags, '-c', source, '-o', directory/(source.stem+'.o')], cwd=repo, check=True)
    exe = directory/'check'
    subprocess.run([*cxx, '-std=c++17', *flags, directory/'test.o', directory/'settings.o',
                    'src/layered/modsets.cpp', 'src/layered/modfiles.cpp', 'src/layered/modimport.cpp',
                    '-pthread', '-lminizip','-larchive', '-lz', '-Wl,--gc-sections', '-Wl,--wrap=opendir',
                    '-o', exe], cwd=repo, check=True)
    for label, install in [('kaiHEN', 'switch'), ('IZ2S', 'iz2s/modules')]:
        root = directory/label
        card = root/'sdmc:'
        if label == 'IZ2S':
            (card/'iz2s').mkdir(parents=True)
            (card/'iz2s/iz2sciv-sd-manifest.json').write_text('{"format":"iz2sciv.sd.v1"}')
        app = card/install/'nx2-brerun'
        first = app/'contents/0100000000001000'
        second = app/'contents/0100000000002000'
        fixtures = {
            first/'profiles/selection.txt': 'Slow\n',
            first/'mods/Slow/romfs/unrelated.bin': 'old',
            second/'profiles/selection.txt': '/slot=3\nTranslation\nTextures\n',
            second/'profiles/presets/Story/selection.txt': '/slot=3\nTranslation\nTextures\n',
            second/'mods/Translation/about.txt': 'Verified translation',
            second/'mods/Translation/romfs/menu.bin': 'translation',
            second/'mods/Translation/romfs/Text-Ω.bin': 'second file',
            second/'mods/Textures/romfs/menu.bin': 'textures',
        }
        for path, content in fixtures.items():
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(content)
        subprocess.run([exe], cwd=root, check=True, timeout=12)
        assert all(path.read_text() == content for path, content in fixtures.items())
print('RomFS conflicts: immediate entry and back during blocked I/O, latest request, preserved priority, read failure and retry passed in both layouts.')
