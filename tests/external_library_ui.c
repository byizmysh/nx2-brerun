// SPDX-License-Identifier: GPL-2.0-or-later
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "external_browser_backend.h"

typedef unsigned Result;
typedef uint64_t u64;
typedef struct { pthread_t id; void (*fn)(void *); void *ctx; } Thread;
#define R_SUCCEEDED(rc) ((rc) == 0)
#define R_FAILED(rc) ((rc) != 0)
#define IZ_DIRECT_ENGINE
#include "external_library_state.h"
static pthread_t main_thread;
static unsigned net_refs, acquired, released, created, closed;
static int thread_failure;
static bool network_available = true;
static bool iz_network_acquire(void) {
    assert(pthread_equal(pthread_self(), main_thread));
    if (!network_available) return false;
    acquired++; net_refs++;
    return true;
}
static void iz_network_release(void) {
    assert(pthread_equal(pthread_self(), main_thread) && net_refs);
    net_refs--; released++;
}
static bool sleep_disabled;
static Result appletIsAutoSleepDisabled(bool *out) {
    assert(pthread_equal(pthread_self(), main_thread));
    *out = sleep_disabled;
    return 0;
}
static Result appletSetAutoSleepDisabled(bool disabled) {
    assert(pthread_equal(pthread_self(), main_thread));
    sleep_disabled = disabled;
    return 0;
}
static Result threadCreate(Thread *t, void (*fn)(void *), void *ctx, void *stack,
                           size_t size, int prio, int core) {
    (void)stack; (void)size; (void)prio; (void)core;
    if (thread_failure == 1) return 1;
    t->fn = fn; t->ctx = ctx; created++;
    return 0;
}
static void *run(void *arg) {
    Thread *t = arg;
    t->fn(t->ctx);
    return NULL;
}
static Result threadStart(Thread *t) {
    if (thread_failure == 2) return 1;
    return pthread_create(&t->id, NULL, run, t);
}
static void threadWaitForExit(Thread *t) { assert(!pthread_join(t->id, NULL)); }
static void threadClose(Thread *t) { (void)t; closed++; }

enum { DIALOG_NONE, DIALOG_EXTERNAL_GAMES, DIALOG_EXTERNAL_SOURCES, DIALOG_LAYERED, VIEW_FILES, VIEW_LIBRARY };
enum { IZ_HOST_SWITCH1 = 1, IZ_HOST_SWITCH2, MENU_ICON_FILES, MENU_ICON_FOLDER_OPEN, MENU_ICON_GAMEPAD_2,
    MENU_ICON_HARD_DRIVE, MENU_ICON_MONITOR, GAME_MENU_BODY_Y, GAME_MENU_ROW_STEP, GAME_MENU_X,
    GAME_MENU_CONTEXT_Y, TEAL, PANEL, TEXT, MUTED, BODY_TEXT, GAME_MENU_WIDTH, BG, FOOTER_TEXT, TITLE_TEXT, FILE_PAGE=10 };
enum { HidNpadButton_A = 1, HidNpadButton_B = 2, HidNpadButton_X = 4, HidNpadButton_Y = 8,
    grid_up = 16, grid_down = 32, HidNpadButton_R = 64, HidNpadButton_L = 128, HidNpadButton_ZR = 256, HidNpadButton_ZL = 512 };
typedef unsigned IzMenuIcon, Scan, SwkbdConfig;
typedef struct { uint64_t title_id, bytes; char title[128]; bool layered_only, switch1, switch2_edition; } Entry;
typedef struct { char name[128]; IzPathHost paths_grant; struct { int kind; } metadata; uint64_t host_candidate; LfsSupport support; } Layered;
typedef struct {
    ExternalLibrary external;
    unsigned dialog, layered_parent, host_platform;
    bool recovery_retry, session_paths;
    uint64_t host_program_id;
    struct { bool active, refresh_donors; } layered_options;
    Entry layered_entry;
    Layered layered;
} Browser;
static unsigned iz_program_platform(uint64_t id) { return id >> 56 == 1 ? IZ_HOST_SWITCH1 : IZ_HOST_SWITCH2; }
static void ignore_arguments(int unused, ...) { (void)unused; }
static const char *keyboard_input;
#define swkbdCreate(k,n) (ignore_arguments(0,k,n),keyboard_input ? 0u : 1u)
#define swkbdConfigMakePresetDefault(...) ignore_arguments(0,__VA_ARGS__)
#define swkbdConfigSetHeaderText(...) ignore_arguments(0,__VA_ARGS__)
#define swkbdConfigSetGuideText(...) ignore_arguments(0,__VA_ARGS__)
#define swkbdConfigSetInitialText(...) ignore_arguments(0,__VA_ARGS__)
#define swkbdConfigSetStringLenMax(...) ignore_arguments(0,__VA_ARGS__)
#define swkbdShow(k,p,n) (ignore_arguments(0,k),snprintf(p,n,"%s",keyboard_input),0u)
#define swkbdClose(...) ignore_arguments(0,__VA_ARGS__)
#define game_menu_page(...) ignore_arguments(0,__VA_ARGS__)
#define experimental_row(...) ignore_arguments(0,__VA_ARGS__)
#define game_menu_icon_row(...) ignore_arguments(0,__VA_ARGS__)
#define game_menu_icon_row_with_action(...) ignore_arguments(0,__VA_ARGS__)
static const char *drawn_notes[8];
static size_t drawn_note_count;
static void wrapped_title(int x, int y, const char *note, int scale, int width) {
    (void)x; (void)y; (void)scale; (void)width;
    if (drawn_note_count < sizeof drawn_notes / sizeof drawn_notes[0])
        drawn_notes[drawn_note_count++] = note;
}
static void draw_background(bool panels) { (void)panels; }
static void draw_file_columns(void) {}
static void draw_file_row(unsigned row, const char *name, const char *type, uint64_t bytes,
                          bool directory, bool active, unsigned type_ink, unsigned icon_ink) {
    ignore_arguments(0, row, name, type, bytes, directory, active, type_ink, icon_ink);
}
static bool displayed_pause, displayed_volume;
void iz_usb_volume_label(char *label, size_t size) {
    assert(!pthread_equal(pthread_self(), main_thread));
    snprintf(label, size, "exFAT · 58.2 GiB · Ready");
}
static void text(int x, int y, const char *label, int color, int background, int size, int width) {
    ignore_arguments(0, x, y, color, background, size, width);
    if (strstr(label, "exFAT") && strstr(label, "58.2 GiB")) displayed_volume = true;
    if (!strcmp(label, "No new progress for 4 s")) {
        assert(color == MUTED);
        displayed_pause = true;
    }
}
#define show_switch2_host_required(...) ignore_arguments(0,__VA_ARGS__)
#define switch_view(...) ignore_arguments(0,__VA_ARGS__)

static atomic_bool wait_for_cancel, entered;
static char server[22] = "192.0.2.1:38700", last_prepare[22], last_launch[22];
static IzExternalGame chosen;
static unsigned launches, begins, prepare_calls;
static uint64_t host_pid = 81;
static int host_protocol = 14;
void lfs_support(LfsSupport *status) {
    *status = (LfsSupport){.answered=host_protocol != 0, .protocol=host_protocol,.usable=host_protocol>=13,.ready_host_pid=host_pid};
}
static int probe_error;
static bool probe_fast7;
int iz_external_image_probe(IzPathHost *host, bool *iz2s_fast7_on_sd) {
    assert(!pthread_equal(pthread_self(), main_thread));
    *host = (IzPathHost){host_pid,14};
    *iz2s_fast7_on_sd = probe_fast7;
    return probe_error;
}
static int browse_error, prepare_error, begin_error;
static unsigned prep_attempts;
static uint64_t archive_bytes = 531, image_bytes = 4096, file_bytes = 1048576;
static bool zelda_directory = true;
static bool empty_address, empty_folder;
static IzExternalSpeed sample = {.measured=true,.mib_per_sec=50,.link=IZ_EXT_LINK_WIRED};
static const uint64_t title = UINT64_C(0x0100000000010000);
static void maybe_wait(bool (*cancel)(void *), void *ctx) {
    if (atomic_load(&wait_for_cancel)) {
        atomic_store(&entered,true);
        while (!cancel(ctx)) sched_yield();
        atomic_store(&wait_for_cancel,false);
    }
}
int iz_external_browse(IzExternalKind kind, const char *endpoint, bool (*cancel)(void *),
                       bool (*found)(const IzExternalGame *, void *), IzExternalFileFound file_found, void *ctx,
                       unsigned *invalid, char resolved[22]) {
    assert(!pthread_equal(pthread_self(), main_thread));
    if (kind == IZ_EXTERNAL_PC) {
        assert(net_refs && file_found);
        if (!empty_address) strcpy(resolved, endpoint[0] ? endpoint : server);
    }
    IzExternalGame game = {.title=title, .image_bytes=image_bytes, .kind=1};
    strcpy(game.folder, "Beta");
    found(&game,ctx);
    maybe_wait(cancel,ctx);
    if (cancel(ctx)) return ECANCELED;
    if (browse_error) return browse_error;
    strcpy(game.folder, "Alpha");
    found(&game,ctx);
    if (kind == IZ_EXTERNAL_USB && prep_attempts == 2) {
        strcpy(game.folder, "/Games/Switch1/Mario - Prepared");
        found(&game,ctx);
    }
    if (file_found) {
        assert(file_found("/", "Mario.nsp", 1048576, ctx));
        assert(file_found("/", "Wonder.nup.001", 2097152, ctx));
        assert(file_found("/Dumps", "Mario.nsp", archive_bytes, ctx));
        assert(file_found("/Dumps", "Wonder.nup.002", 256, ctx));
        assert(file_found("/Dumps", "notes.txt", 37, ctx));
    }
    *invalid = 1;
    return 0;
}
static int directory_error;
static bool prepared_folder;
int iz_usb_list_directory(const char *path, IzExternalVisit visit, bool (*cancel)(void *), void *ctx) {
    assert(!pthread_equal(pthread_self(), main_thread));
    maybe_wait(cancel, ctx);
    if (cancel(ctx)) return ECANCELED;
    if (!strcmp(path, "/")) {
        assert(visit("Mario.nsp", false, file_bytes, ctx));
        assert(visit("Wonder.nup.001", false, 2097152, ctx));
        assert(visit("Zelda", zelda_directory, 0, ctx));
        assert(visit("mods", true, 0, ctx));
        assert(visit("notes.txt", false, 10, ctx));
    } else if (!strcmp(path, "/mods")) {
        assert(visit("Costume.ZIP", false, 256, ctx));
        assert(visit("Texture.7z", false, 512, ctx));
        assert(visit("notes.txt", false, 10, ctx));
    } else {
        assert(!strcmp(path, "/Zelda"));
        if (prepared_folder) {
            assert(visit("exefs", true, 0, ctx));
            assert(visit("romfs.bin", false, 4096, ctx));
        }
    }
    return directory_error;
}

static int copy_error;
#include "usb_import.h"
bool iz_usb_nup_candidate(const char *name) { return !strcmp(name, "Wonder.nup.001"); }
bool iz_usb_dump_candidate(const char *name) {
    return iz_usb_nup_candidate(name) || !strcmp(name, "Mario.nsp");
}
static unsigned direct_launches;
static int direct_error;
int iz_usb_nup_reader_open(const IzExternalSource *src, const char *path, bool (*cancel)(void *),
                           void *user, struct IzUsbDumpReader **reader, NupSource *source) {
    (void)src; (void)reader;
    assert(!pthread_equal(pthread_self(), main_thread));
    assert(!strcmp(path,"/Wonder.nup.001"));
    maybe_wait(cancel,user);
    *source = (NupSource){.size = 2097152};
    return cancel(user) ? ECANCELED : direct_error;
}
void iz_usb_nup_reader_close(struct IzUsbDumpReader *reader) { assert(!reader); }
bool nup_open(Nup *nup, NupSource source, const char **error) { (void)nup; (void)error; return source.size == 2097152; }
void nup_close(Nup *nup) { (void)nup; }
size_t nup_layers(const Nup *nup, const NupPackage **layers) { (void)nup; (void)layers; return 0; }
const NupPackage *nup_program(const Nup *nup, const NupPackage *const *layers, size_t count, uint64_t *id) {
    (void)nup; (void)layers;
    assert(!count);
    static const NupPackage program = {0};
    *id = UINT64_C(0x040015100b514000);
    return &program;
}
int iz_nup_startup_account(const Nup *nup, const NupPackage *const *layers, size_t count) {
    (void)nup; (void)layers; (void)count;
    return 0;
}
static bool queue_direct_with_account(Browser *b, const char *self, const char *path, uint64_t id,
                                      const uint64_t profile[2], int account) {
    (void)b;
    assert(self && !profile && account == 0 && id == UINT64_C(0x040015100b514000));
    if (b->external.kind == IZ_EXTERNAL_PC)
        assert(!strcmp(path,"pc:/192.0.2.1:38700/040015100b514000/Wonder.nup.001"));
    else assert(!strcmp(path,"usb:/040015100b514000/Wonder.nup.001"));
    direct_launches++;
    return true;
}
int iz_pc_source_open(IzExternalSource *src, const char *endpoint, bool (*cancel)(void *), void *ctx, char resolved[22]) {
    (void)src;
    assert(net_refs && !strcmp(endpoint, server));
    strcpy(resolved, endpoint);
    return cancel(ctx) ? ECANCELED : 0;
}
void iz_pc_source_close(IzExternalSource *src) { (void)src; assert(net_refs); }
int iz_usb_source_open_cancellable(IzExternalSource *src, bool (*cancel)(void *), void *ctx) {
    (void)src;
    return cancel(ctx) ? ECANCELED : 0;
}
int iz_usb_source_close(IzExternalSource *src) { (void)src; return 0; }
int iz_usb_import_dump(const IzExternalSource *src, const char *path, const char *name, uint64_t bytes,
                       const char *games_dir, bool (*cancel)(void *), IzUsbImportProgress progress,
                       void *ctx, char destination[512]) {
    (void)src;
    assert(!pthread_equal(pthread_self(), main_thread));
    assert(!strcmp(path,"/") && !strcmp(games_dir,"sdmc:/Games") && iz_usb_dump_candidate(name));
    progress(ctx, bytes, bytes);
    maybe_wait(cancel,ctx);
    if (cancel(ctx)) return ECANCELED;
    strcpy(destination,"sdmc:/Games/Switch2/Wonder");
    return copy_error;
}
#include "mod_archive.h"
bool iz_usb_mod_candidate(const char *name) { return iz_mod_archive_suffix(name) != 0; }
static unsigned mod_copies, mod_installs;
static int mod_result = 1;
int iz_usb_copy_mod_archive(const IzExternalSource *src, const char *path, const char *name, uint64_t bytes,
                            const char *data, bool (*cancel)(void *), IzUsbImportProgress progress, void *ctx) {
    (void)src;
    assert(!pthread_equal(pthread_self(), main_thread));
    assert(!strcmp(data, "sdmc:/data/game") && !strcmp(path, "/mods") && iz_usb_mod_candidate(name));
    ++mod_copies;
    progress(ctx, bytes, bytes);
    maybe_wait(cancel, ctx);
    return cancel(ctx) ? ECANCELED : 0;
}
int iz_modarchive_auto(const char *data, const char *name, uint64_t program, bool uploaded, bool (*cancel)(void *),
                       void (*progress)(void *, const char *), void *ctx, char *message, size_t room) {
    (void)progress;
    assert(!pthread_equal(pthread_self(), main_thread) && !strcmp(data, "sdmc:/data/game"));
    assert(program == title && uploaded && !cancel(ctx) && iz_usb_mod_candidate(name));
    ++mod_installs;
    if (mod_result < 0) snprintf(message, room, "The archive contains resources for a different title.");
    return mod_result;
}
#include "usb_prepare.h"
static bool prep_existing;
bool iz_usb_prepare_candidate(const char *name) { return !strcmp(name, "Mario.nsp"); }
int iz_usb_prepare_switch(const char *folder, const char *name, const char *self, const char *confirmed,
                          bool (*cancel)(void *), void (*progress)(void *, const IzLayeredProgress *), void *ctx,
                          IzLayeredProgress *result, char installed[512]) {
    assert(!pthread_equal(pthread_self(), main_thread));
    assert((!strcmp(folder,"/") || !strcmp(folder,"/Dumps")) &&
           !strcmp(self,"self") && iz_usb_prepare_candidate(name));
    *result = (IzLayeredProgress){.done = 25, .total = 50, .stage = IZ_USB_STAGE_READ};
    progress(ctx,result);
    maybe_wait(cancel,ctx);
    if (cancel(ctx)) return ECANCELED;
    if (prep_existing) {
        assert(!confirmed[0]);
        strcpy(installed, "sdmc:/" IZ_USB_SD_LIBRARY "/Mario - RomFS");
        return 0;
    }
    if (!prep_attempts++) {
        assert(!confirmed[0]);
        strcpy(result->recovery,"brusb:/Games/Switch1/.archive-abc");
        return EEXIST;
    }
    assert(!strcmp(confirmed,"brusb:/Games/Switch1/.archive-abc"));
    result->finished = true;
    strcpy(installed, "sdmc:/" IZ_USB_SD_LIBRARY "/Mario - RomFS");
    return 0;
}
static unsigned romfs_installs;
int iz_usb_install_romfs(const IzExternalGame *game, bool (*cancel)(void *),
                         void (*progress)(void *, const IzLayeredProgress *), void *ctx,
                         IzLayeredProgress *result, char installed[512]) {
    assert(!pthread_equal(pthread_self(), main_thread) && (game->title == title || !strcmp(game->folder, "/Zelda")));
    ++romfs_installs;
    *result = (IzLayeredProgress){.done = 25, .total = 50, .stage = IZ_USB_STAGE_SD_WRITE};
    progress(ctx,result);
    maybe_wait(cancel,ctx);
    if (cancel(ctx)) return ECANCELED;
    strcpy(installed, "sdmc:/" IZ_USB_SD_LIBRARY "/Alpha - RomFS");
    return 0;
}
static unsigned removals;
bool iz_usb_unfinished_name(const char *folder, const char *name) {
    return !strcmp(folder,"/Games/Switch1") && !strcmp(name,".unpacking-archive-1234567890abcdef-1");
}
int iz_usb_remove_unfinished(const char *folder, const char *name, bool (*cancel)(void *), void *ctx) {
    assert(!pthread_equal(pthread_self(), main_thread) && iz_usb_unfinished_name(folder,name));
    if (cancel(ctx)) return ECANCELED;
    ++removals;
    return 0;
}
static unsigned options_open, options_reads;
static int options_error;
int iz_external_read_options(IzExternalKind kind, const char *endpoint, const IzExternalGame *game,
                             bool (*cancel)(void *), void *ctx, IzExternalOptions *options) {
    assert(!pthread_equal(pthread_self(), main_thread));
    assert(kind == IZ_EXTERNAL_PC && net_refs && !strcmp(endpoint,"192.0.2.11:33000"));
    assert(game->title == title && !strcmp(game->folder,"Beta"));
    maybe_wait(cancel,ctx);
    ++options_reads;
    *options = (IzExternalOptions){.kind=3, .aspace=-1, .name="An Edition"};
    return options_error;
}
static int iz_layered_external_options_begin(Layered *l, const char *app, const IzExternalGame *game,
                                             const IzExternalOptions *options) {
    assert(pthread_equal(pthread_self(),main_thread) && !net_refs && app);
    assert(game->title == title && options->kind == 3 && !strcmp(options->name,"An Edition"));
    strcpy(l->name, options->name);
    ++options_open;
    return 0;
}
int iz_external_prepare_measured(IzExternalKind kind, const char *endpoint,IzExternalGame *game,
                        bool (*cancel)(void *),void *ctx,char *local,size_t cap,IzExternalSpeed *speed) {
    *speed = sample;
    prepare_calls++;
    assert(!pthread_equal(pthread_self(),main_thread));
    if (kind == IZ_EXTERNAL_PC) assert(net_refs && endpoint[0]);
    strcpy(last_prepare,endpoint);
    chosen = *game;
    maybe_wait(cancel,ctx);
    if (!empty_folder) snprintf(local,cap,"sdmc:/cache/exefs");
    return prepare_error;
}
static int iz_layered_external_begin(Layered *l,const char *self,const IzExternalGame *game,
                                     const char *local,IzExternalKind kind,const char *endpoint,IzPathHost grant) {
    assert(grant.pid == host_pid && grant.protocol == 14);
    assert(pthread_equal(pthread_self(),main_thread) && self);
    assert(!net_refs && !strcmp(local,"sdmc:/cache/exefs"));
    assert(game->title==chosen.title && !strcmp(game->folder,chosen.folder));
    assert(kind==IZ_EXTERNAL_PC || !endpoint[0]);
    begins++;
    strcpy(last_launch,endpoint);
    snprintf(l->name,sizeof l->name,"%s", "Prepared title");
    l->support.usable = true;
    l->metadata.kind = game->kind;
    return begin_error;
}
static void layered_request_start(Browser *b,const char *self) {
    assert(self && b->layered_parent==DIALOG_EXTERNAL_GAMES && b->dialog==DIALOG_LAYERED);
    assert(b->layered_entry.layered_only && b->layered_entry.title_id==chosen.title);
    assert(b->layered.host_candidate==b->host_program_id);
    launches++;
}
static uint64_t ticks;
static unsigned watch_calls, stops;
static int watch_result;
static bool watching;
static uint64_t armGetSystemTick(void) { return ticks; }
static uint64_t armNsToTicks(uint64_t ns) { return ns; }
int iz_usb_watch_drive(bool first) {
    assert(pthread_equal(pthread_self(), main_thread));
    assert(watching == !first);
    ++watch_calls;
    watching = watch_result >= 0;
    return watch_result;
}
void iz_usb_watch_close(void) {
    assert(watching && pthread_equal(pthread_self(), main_thread));
    watching=false;
    ++stops;
}
static unsigned image_calls;
static void br_external_direct(Browser *b, const char *self, const char *folder,
                               const char *name, uint64_t size, uint64_t id) {
    assert(!b->external.job && self && folder && size);
    if (name) assert(!id && !strcmp(name,"Mario.nsp") && !strcmp(folder,"/Dumps"));
    else assert(id==title);
    ++image_calls;
}
static bool remember_pc_link(Browser *b,const char *address) { (void)b; (void)address;return true; }
#include "external_library_ui.inc"

static void finish(Browser *b) {
    while (b->external.job) {
        poll_external_library(b,"self");
        sched_yield();
    }
}
static void hold(void) {
    atomic_store(&entered,false);
    atomic_store(&wait_for_cancel,true);
}
static void wait_active(void) { while (!atomic_load(&entered)) sched_yield(); }

static void check_hotplug(void) {
    Browser b = {0};
    Scan scan = 0;
    b.dialog=DIALOG_EXTERNAL_SOURCES;
    b.external.kind=IZ_EXTERNAL_USB;
    assert(!poll_external_library(&b,"self") && !watch_calls);
    b.dialog=DIALOG_EXTERNAL_GAMES;
    assert(!poll_external_library(&b,"self") && watching && watch_calls==1);
    assert(!poll_external_library(&b,"self") && watch_calls==1);
    watch_result=1;
    ticks+=500000000;
    assert(poll_external_library(&b,"self") && b.external.job && !watching && stops==1);
    unsigned calls=watch_calls;
    finish(&b);
    assert(watch_calls==calls && b.external.count);
    watch_result=0;
    assert(!poll_external_library(&b,"self") && watching);
    watch_result=2;
    ticks+=500000000;
    assert(poll_external_library(&b,"self") && watching && !b.external.job);
    assert(!b.external.count && strstr(b.external.message,"disconnected"));
    watch_result=0;
    calls++;
    update_external_library(&b,&scan,"self",HidNpadButton_B);
    assert(!watching && b.dialog==DIALOG_EXTERNAL_SOURCES);
    ticks+=1000000000;
    assert(!poll_external_library(&b,"self") && watch_calls==calls+1);
    b.dialog=DIALOG_EXTERNAL_GAMES;
    watch_result=-1;
    assert(!poll_external_library(&b,"self") && !watching && watch_calls==calls+2);
    ticks+=1000000000;
    assert(!poll_external_library(&b,"self") && watch_calls==calls+2);
    watch_result=0;
    update_external_library(&b,&scan,"self",HidNpadButton_X);
    assert(b.external.job);
    finish(&b);
    assert(!poll_external_library(&b,"self") && watching);
    external_close(&b.external);
    assert(!watching);
}
static void check_usb_mods(void) {
    Browser b = {.dialog = DIALOG_LAYERED};
    Scan scan = 0;
    ExternalLibrary *ext = &b.external;
    host_protocol = 0;
    ext->mod_picker = true;
    ext->mod_program = title;
    strcpy(ext->mod_data, "sdmc:/data/game");
    strcpy(ext->mod_game, "Example game");
    external_open_list(&b, IZ_EXTERNAL_USB, "/", NULL);
    finish(&b);
    assert(ext->files.count == 2 && !strcmp(ext->files.rows[0].name, "mods"));
    assert(update_external_library(&b,&scan,"self",HidNpadButton_A));
    finish(&b);
    assert(ext->files.count == 2 && !strcmp(ext->files.rows[0].name, "Costume.ZIP"));
    assert(!update_external_library(&b,&scan,"self",HidNpadButton_ZR));
    assert(!update_external_library(&b,&scan,"self",HidNpadButton_Y));
    draw_external_library(&b);
    hold();
    assert(update_external_library(&b,&scan,"self",HidNpadButton_A));
    wait_active();
    assert(ext->job->file_action == USB_FILE_IMPORT_MOD && sleep_disabled);
    assert(update_external_library(&b,&scan,"self",HidNpadButton_B));
    finish(&b);
    assert(!sleep_disabled && !ext->mod_changed && !mod_installs && strstr(ext->message,"Import cancelled"));
    assert(update_external_library(&b,&scan,"self",HidNpadButton_A));
    finish(&b);
    assert(mod_copies == 2 && mod_installs == 1 && ext->mod_changed && strstr(ext->message,"Mod installed"));
    assert(!strcmp(ext->file_path, "/mods") && ext->files.count == 2);
    mod_result = 0;
    assert(update_external_library(&b,&scan,"self",HidNpadButton_A));
    finish(&b);
    assert(mod_installs == 2 && strstr(ext->message,"already installed"));
    mod_result = -1;
    assert(update_external_library(&b,&scan,"self",grid_down));
    assert(update_external_library(&b,&scan,"self",HidNpadButton_A));
    finish(&b);
    assert(mod_installs == 3 && strstr(ext->message,"different title"));
    assert(update_external_library(&b,&scan,"self",HidNpadButton_B));
    finish(&b);
    assert(update_external_library(&b,&scan,"self",HidNpadButton_B));
    assert(b.dialog == DIALOG_LAYERED && ext->mod_return && !ext->mod_picker);
    external_close(ext);
}
static void check_usb_files(void) {
    Browser b = {.dialog = DIALOG_EXTERNAL_SOURCES};
    Scan scan = 0;
    ExternalLibrary *ext = &b.external;
    ext->source_row = LIBRARY_SOURCE_USB_FILES;
    assert(update_external_library(&b, &scan, "self", HidNpadButton_A));
    finish(&b);
    assert(ext->files.count == 4 && !ext->count && !strcmp(ext->file_path, "/"));
    assert(!strcmp(ext->files.rows[0].name, "mods") && !strcmp(ext->files.rows[1].name, "Zelda"));
    assert(update_external_library(&b,&scan,"self",HidNpadButton_Y));
    finish(&b);
    assert(ext->show_all_files && ext->files.count == 5);
    assert(update_external_library(&b,&scan,"self",HidNpadButton_R) && ext->file_selected == 4);
    assert(update_external_library(&b,&scan,"self",HidNpadButton_L) && !ext->file_selected);
    assert(update_external_library(&b,&scan,"self",HidNpadButton_Y));
    finish(&b);
    assert(!ext->show_all_files && ext->files.count == 4);
    displayed_volume = false;
    draw_external_library(&b);
    assert(displayed_volume);
    update_external_library(&b, &scan, "self", grid_down);
    update_external_library(&b, &scan, "self", HidNpadButton_A);
    finish(&b);
    assert(!strcmp(ext->file_path, "/Zelda") && !ext->files.count && strstr(ext->message, "No matching files"));
    update_external_library(&b, &scan, "self", HidNpadButton_B);
    finish(&b);
    assert(ext->file_selected == 1 && ext->files.count == 4);
    update_external_library(&b, &scan, "self", grid_down);
    hold();
    assert(update_external_library(&b, &scan, "self", HidNpadButton_ZL));
    wait_active();
    assert(ext->job->file_action == USB_FILE_PREPARE_SWITCH);
    assert(sleep_disabled && atomic_load(&ext->job->prepare_phase) == USB_PREPARE_READ);
    draw_external_library(&b);
    assert(!displayed_pause);
    ticks += armNsToTicks(4000000000);
    draw_external_library(&b);
    assert(displayed_pause);
    assert(update_external_library(&b, &scan, "self", HidNpadButton_B));
    finish(&b);
    assert(!sleep_disabled && strstr(ext->message,"Preparation cancelled"));
    assert(update_external_library(&b, &scan, "self", HidNpadButton_ZL));
    finish(&b);
    assert(strstr(ext->message,"keep it and retry") && ext->prep_confirmation[0]);
    assert(update_external_library(&b, &scan, "self", HidNpadButton_ZL));
    finish(&b);
    assert(strstr(ext->message,"RomFS ready on microSD") && !ext->prep_confirmation[0] && prep_attempts == 2);
    assert(strstr(ext->installed_game,"Mario - RomFS"));
    ext->installed_game[0] = 0;
    prep_existing = true;
    probe_error = ENOTSUP;
    probe_fast7 = true;
    assert(update_external_library(&b, &scan, "self", HidNpadButton_ZL));
    finish(&b);
    assert(strstr(ext->installed_game,"Mario - RomFS") && prep_attempts == 2 && !ext->review && !prepare_calls);
    ext->installed_game[0] = 0;
    probe_fast7 = false;
    probe_error = 0;
    prep_existing = false;
    assert(!ext->job && !launches && ext->files.rows[2].bytes == 1048576);
    update_external_library(&b, &scan, "self", grid_up);
    assert(!ext->message[0]);
    update_external_library(&b, &scan, "self", grid_down);
    update_external_library(&b, &scan, "self", HidNpadButton_X);
    finish(&b);
    assert(ext->file_selected == 2);
    hold();
    assert(update_external_library(&b, &scan, "self", HidNpadButton_ZR));
    wait_active();
    assert(ext->job && !strcmp(ext->job->copy_name, "Mario.nsp"));
    draw_external_library(&b);
    assert(update_external_library(&b, &scan, "self", HidNpadButton_B));
    finish(&b);
    assert(!ext->sd_changed && strstr(ext->message, "cancelled") && b.dialog == DIALOG_EXTERNAL_GAMES);
    copy_error = EEXIST;
    assert(update_external_library(&b, &scan, "self", HidNpadButton_ZR));
    finish(&b);
    assert(!ext->sd_changed && strstr(ext->message, "already exists"));
    copy_error = 0;
    assert(update_external_library(&b, &scan, "self", HidNpadButton_ZR));
    finish(&b);
    assert(ext->sd_changed && strstr(ext->message, "Games/Switch2/Wonder") && ext->files.count == 4);
    update_external_library(&b, &scan, "self", grid_down);
    direct_error = EBADMSG;
    assert(update_external_library(&b, &scan, "self", HidNpadButton_A));
    finish(&b);
    assert(!direct_launches && strstr(ext->message, "Check the game"));
    direct_error = 0;
    hold();
    assert(update_external_library(&b, &scan, "self", HidNpadButton_A));
    wait_active();
    assert(update_external_library(&b, &scan, "self", HidNpadButton_B));
    finish(&b);
    assert(!direct_launches && strstr(ext->message,"Launch cancelled"));
    assert(update_external_library(&b, &scan, "self", HidNpadButton_A));
    finish(&b);
    assert(direct_launches == 1);
    directory_error = EIO;
    update_external_library(&b, &scan, "self", HidNpadButton_X);
    finish(&b);
    assert(!ext->files.count && strstr(ext->message, "Read folder"));
    directory_error = 0;
    watch_result = 1;
    assert(poll_external_library(&b, "self") && ext->job);
    finish(&b);
    assert(ext->files.count == 4 && !ext->count);
    watch_result = 2;
    assert(poll_external_library(&b, "self") && !ext->files.count && !ext->job);
    assert(strstr(ext->message, "disconnected"));
    watch_result = 0;
    update_external_library(&b, &scan, "self", HidNpadButton_B);
    assert(b.dialog == DIALOG_EXTERNAL_SOURCES);
    ext->source_row = LIBRARY_SOURCE_USB;
    hold();
    update_external_library(&b, &scan, "self", HidNpadButton_A);
    wait_active();
    update_external_library(&b, &scan, "self", HidNpadButton_R);
    finish(&b);
    assert(!ext->count && ext->files.count == 4 && !net_refs);
    // The device vanished while reading a child folder. The watcher may be
    // unavailable, so X must read the new volume's root on the first try.
    update_external_library(&b, &scan, "self", grid_down);
    assert(!strcmp(ext->files.rows[ext->file_selected].name, "Zelda"));
    prepared_folder = true;
    directory_error = ENODEV;
    update_external_library(&b, &scan, "self", HidNpadButton_A);
    finish(&b);
    prepared_folder = false;
    assert(!ext->files.count && !ext->has_usb_game && !strcmp(ext->file_path, "/"));
    assert(ext->usb_disconnected && !ext->last_scan[IZ_EXTERNAL_USB][0] && !ext->usb_volume[0]);
    watch_result = -1;
    assert(!poll_external_library(&b, "self") && !watching);
    directory_error = 0;
    update_external_library(&b, &scan, "self", HidNpadButton_X);
    finish(&b);
    assert(ext->files.count == 4 && !strcmp(ext->file_path, "/"));
    assert(!ext->usb_disconnected);
    watch_result = 0;
    update_external_library(&b, &scan, "self", HidNpadButton_B);
    assert(b.dialog == DIALOG_EXTERNAL_SOURCES && !ext->file_path[0]);
    external_close(ext);
    assert(created == closed);
    puts("USB file browser: folder navigation, ordinary images, focus, errors, hotplug and cancelled scan passed.");
}
static void reconnect_usb(Browser *b) {
    watch_result = 2;
    ticks += 500000000;
    assert(poll_external_library(b,"self") && !external_total(&b->external));
    watch_result = 1;
    ticks += 500000000;
    assert(poll_external_library(b,"self") && b->external.job);
    watch_result = 0;
    finish(b);
}

static void check_source_focus(void) {
    Browser b = {0};
    Scan scan = 0;
    ExternalLibrary *ext = &b.external;
    external_select_source(&b,IZ_EXTERNAL_USB);
    finish(&b);
    assert(ext->count == 2 && !strcmp(ext->archives.rows[0].name,"/Dumps/Mario.nsp"));
    ext->selected = ext->count;
    reconnect_usb(&b);
    assert(ext->selected == ext->count);
    archive_bytes += UINT64_C(1) << 32;
    reconnect_usb(&b);
    assert(ext->archives.rows[0].bytes == archive_bytes && ext->selected == 0);

    // A prepared folder can also change despite keeping its title and path.
    ext->selected = 1;
    reconnect_usb(&b);
    assert(ext->selected == 1);
    image_bytes++;
    reconnect_usb(&b);
    assert(ext->items[1].image_bytes == image_bytes && ext->selected == 0);

    // The USB file view may be refreshed before a disconnect event arrives.
    external_open_list(&b,IZ_EXTERNAL_USB,"/",NULL);
    finish(&b);
    assert(!strcmp(ext->files.rows[2].name,"Mario.nsp"));
    ext->file_selected = 2;
    assert(update_external_library(&b,&scan,"self",HidNpadButton_X));
    finish(&b);
    assert(ext->file_selected == 2);
    ++file_bytes;
    assert(update_external_library(&b,&scan,"self",HidNpadButton_X));
    finish(&b);
    assert(ext->files.rows[2].bytes == file_bytes && ext->file_selected == 0);
    ext->file_selected = 1;
    assert(update_external_library(&b,&scan,"self",HidNpadButton_Y));
    finish(&b);
    assert(ext->file_selected == 1 && ext->files.rows[1].directory);
    // The old folder scan is still running as the user returns to the
    // parent on the replacement drive. Its same-name entry is now a file.
    hold();
    assert(update_external_library(&b,&scan,"self",HidNpadButton_A));
    wait_active();
    zelda_directory = false;
    assert(update_external_library(&b,&scan,"self",HidNpadButton_B));
    assert(ext->rescan);
    finish(&b);
    assert(!strcmp(ext->file_path,"/") && ext->files.count == 5 && ext->file_selected == 0);

    external_select_source(&b,IZ_EXTERNAL_PC);
    finish(&b);
    ext->selected = ext->count;
    browse_error = ECONNRESET;
    assert(update_external_library(&b,&scan,"self",HidNpadButton_X));
    finish(&b);
    assert(!external_total(ext));
    browse_error = 0;
    assert(update_external_library(&b,&scan,"self",HidNpadButton_X));
    finish(&b);
    assert(ext->selected == ext->count && !strcmp(ext->resolved,server));
    strcpy(server,"192.0.2.2:38700");
    assert(update_external_library(&b,&scan,"self",HidNpadButton_X));
    finish(&b);
    assert(!ext->selected && !strcmp(ext->resolved,server));
    external_close(ext);
    assert(!net_refs && acquired == released && created == closed);
    puts("External focus: USB reconnect, changed size, changed row type and server selection passed.");
}

static void check_usb_cleanup(void) {
    Browser b = {.dialog = DIALOG_EXTERNAL_GAMES};
    Scan scan = 0;
    ExternalLibrary *ext = &b.external;
    ext->kind = IZ_EXTERNAL_USB;
    strcpy(ext->file_path,"/Games/Switch1");
    ext->files.rows = calloc(2,sizeof *ext->files.rows);
    assert(ext->files.rows);
    ext->files.count = ext->files.capacity = 2;
    ext->files.rows[0] = (UsbFileRow){strdup(".unpacking-archive-1234567890abcdef-1"),0,true};
    ext->files.rows[1] = (UsbFileRow){strdup("Finished game"),0,true};
    assert(update_external_library(&b,&scan,"self",HidNpadButton_ZR) && ext->delete_confirmation && !ext->job && !removals);
    draw_external_library(&b);
    assert(update_external_library(&b,&scan,"self",HidNpadButton_B) && !ext->delete_confirmation && !removals);
    assert(update_external_library(&b,&scan,"self",HidNpadButton_ZR) && ext->delete_confirmation);
    assert(update_external_library(&b,&scan,"self",HidNpadButton_A) && ext->job);
    finish(&b);
    assert(removals == 1 && ext->files.count == 1 && !ext->delete_confirmation);
    assert(!strcmp(ext->files.rows[0].name,"Finished game") && strstr(ext->message,"removed"));
    assert(!update_external_library(&b,&scan,"self",HidNpadButton_ZR));
    external_close(ext);
}
static void check_usb_archives(void) {
    Browser b = {.dialog = DIALOG_EXTERNAL_SOURCES, .host_platform = IZ_HOST_SWITCH2};
    Scan scan = 0;
    ExternalLibrary *ext = &b.external;
    ext->source_row = LIBRARY_SOURCE_USB;
    assert(update_external_library(&b, &scan, "self", HidNpadButton_A));
    finish(&b);
    assert(ext->count == 2 && ext->archives.count == 3 && !ext->file_path[0]);
    assert(strstr(ext->last_scan[IZ_EXTERNAL_USB], "5 items"));
    IzExternalGame classic = {.title=0x0100000000001000ULL, .kind=1};
    assert(strstr(external_folder_action(&classic,true),"LayeredFS"));
    assert(strstr(external_folder_action(&classic,false),"Install on SD"));
    assert(strstr(external_folder_action(&classic,false),"Direct"));
    classic.kind=2;
    assert(!strstr(external_folder_action(&classic,false),"Direct"));
    assert(!strcmp(ext->archives.rows[0].name, "/Dumps/Mario.nsp"));
    ext->selected = ext->count;
    assert(update_external_library(&b, &scan, "self", HidNpadButton_X));
    finish(&b);
    assert(ext->selected == ext->count);
    assert(update_external_library(&b,&scan,"self",HidNpadButton_A));
    assert(image_calls==1 && !ext->job);
    hold();
    assert(update_external_library(&b, &scan, "self", HidNpadButton_ZL));
    wait_active();
    assert(!strcmp(ext->job->file_path, "/Dumps") && !strcmp(ext->job->copy_name, "Mario.nsp"));
    assert(update_external_library(&b, &scan, "self", HidNpadButton_B));
    finish(&b);
    assert(!prep_attempts && strstr(ext->message, "cancelled"));
    assert(update_external_library(&b, &scan, "self", HidNpadButton_ZL));
    finish(&b);
    assert(ext->prep_confirmation[0]);
    assert(update_external_library(&b, &scan, "self", HidNpadButton_ZL));
    finish(&b);
    assert(strstr(ext->installed_game,"Mario - RomFS"));
    ext->installed_game[0] = 0;
    ext->selected = 0;
    hold();
    assert(update_external_library(&b, &scan, "self", HidNpadButton_ZL));
    wait_active();
    assert(ext->job->file_action == USB_FILE_INSTALL_ROMFS && sleep_disabled);
    assert(update_external_library(&b, &scan, "self", HidNpadButton_B));
    finish(&b);
    assert(!ext->installed_game[0] && strstr(ext->message,"cancelled"));
    assert(update_external_library(&b, &scan, "self", HidNpadButton_ZL));
    finish(&b);
    assert(romfs_installs == 2 && strstr(ext->installed_game,"Alpha - RomFS") && !prepare_calls && !launches);
    ext->selected = external_total(ext) - 1;
    assert(update_external_library(&b, &scan, "self", HidNpadButton_A));
    finish(&b);
    assert(direct_launches == 1);
    external_close(ext);
}

int main(int argc, char **argv) {
    main_thread = pthread_self();
    if (argc == 2 && !strcmp(argv[1], "protocol")) {
        Browser b = {.dialog=DIALOG_EXTERNAL_SOURCES};
        Scan scan = 0;
        host_protocol = 13;
        b.external.source_row = LIBRARY_SOURCE_USB;
        assert(update_external_library(&b,&scan,"self",HidNpadButton_A));
        finish(&b);
        assert(b.dialog == DIALOG_EXTERNAL_GAMES && b.external.archives.count == 3);
        assert(update_external_library(&b,&scan,"self",HidNpadButton_B));
        host_protocol = 0;
        b.external.source_row = LIBRARY_SOURCE_PC;
        assert(update_external_library(&b,&scan,"self",HidNpadButton_A));
        finish(&b);
        assert(!net_refs && b.external.archives.count == 3);
        assert(update_external_library(&b,&scan,"self",HidNpadButton_ZL));
        assert(!b.external.job && strstr(b.external.message,"protocol 14") && strstr(b.external.message,"Press A"));
        assert(update_external_library(&b,&scan,"self",HidNpadButton_A));
        assert(image_calls==1 && !b.external.job);
        b.external.selected = b.external.count;
        assert(update_external_library(&b,&scan,"self",HidNpadButton_A));
        assert(image_calls==2 && !b.external.job);
        b.external.selected = b.external.count + 2;
        assert(update_external_library(&b,&scan,"self",HidNpadButton_A));
        finish(&b);
        assert(direct_launches == 1 && !net_refs);
        assert(update_external_library(&b,&scan,"self",HidNpadButton_B));
        b.external.source_row = LIBRARY_SOURCE_USB_FILES;
        assert(update_external_library(&b,&scan,"self",HidNpadButton_A));
        finish(&b);
        assert(b.external.files.count && b.external.file_path[0]);
        prepared_folder = true;
        update_external_library(&b,&scan,"self",grid_down);
        update_external_library(&b,&scan,"self",HidNpadButton_A);
        finish(&b);
        assert(b.external.has_usb_game && !strcmp(b.external.file_path, "/Zelda"));
        assert(update_external_library(&b,&scan,"self",HidNpadButton_ZR));
        finish(&b);
        assert(romfs_installs == 1 && b.external.installed_game[0] && !prepare_calls && !net_refs);
        external_close(&b.external);
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "focus")) { check_source_focus(); return 0; }
    if (argc == 2 && !strcmp(argv[1], "hotplug")) { check_hotplug(); return 0; }
    if (argc == 2 && !strcmp(argv[1], "mods")) { check_usb_mods(); return 0; }
    if (argc == 2 && !strcmp(argv[1], "files")) { check_usb_files(); return 0; }
    if (argc == 2 && !strcmp(argv[1], "archives")) { check_usb_archives(); return 0; }
    if (argc == 2 && !strcmp(argv[1], "cleanup")) { check_usb_cleanup(); return 0; }
    Browser b = {.dialog = DIALOG_EXTERNAL_SOURCES, .host_platform=IZ_HOST_SWITCH1, .host_program_id=title+42};
    Scan scan = 0;
    ExternalLibrary *ext = &b.external;
    b.layered.paths_grant = (IzPathHost){host_pid,14};
    assert(ext->source_row==LIBRARY_SOURCE_SD);
    draw_external_library(&b);
    assert(!drawn_note_count);
    for (unsigned row = LIBRARY_SOURCE_USB; row <= LIBRARY_SOURCE_PC; ++row) {
        ext->source_row = row;
        drawn_note_count = 0;
        draw_external_library(&b);
        assert(drawn_note_count == 3);
        assert(strstr(drawn_notes[0], row == LIBRARY_SOURCE_USB ? "USB drive" : "PC Link"));
        assert(strstr(drawn_notes[1], "freeze") && strstr(drawn_notes[1], "Unsaved"));
        assert(strstr(drawn_notes[2], "HOME") && strstr(drawn_notes[2], "restore the donor"));
    }
    ext->source_row=LIBRARY_SOURCE_PC;
    keyboard_input="192.168.0.2";
    external_pc_address(&b);
    assert(!strcmp(ext->pc_address,"192.168.0.2:28380"));
    keyboard_input="192.168.0.2:99999";
    external_pc_address(&b);
    assert(!strcmp(ext->pc_address,"192.168.0.2:28380") && strstr(ext->message,"IPv4"));
    keyboard_input="";
    external_pc_address(&b);
    assert(!ext->pc_address[0] && strstr(ext->message,"Automatic"));
    keyboard_input=NULL;
    ext->source_row = LIBRARY_SOURCE_SD;
    update_external_library(&b,&scan,"self",HidNpadButton_A);
    assert(b.dialog==DIALOG_NONE && !created && !acquired);

    hold();
    external_select_source(&b,IZ_EXTERNAL_PC);
    wait_active();
    update_external_library(&b,&scan,"self",HidNpadButton_B);
    external_select_source(&b,IZ_EXTERNAL_USB);
    assert(ext->rescan);
    finish(&b);
    assert(ext->kind==IZ_EXTERNAL_USB && !ext->resolved[0] && ext->invalid==1 && ext->count==2);
    assert(!strcmp(ext->items[0].folder,"Alpha") && !net_refs && acquired==released);
    draw_external_library(&b);

    external_select_source(&b,IZ_EXTERNAL_PC);
    finish(&b);
    assert(!strcmp(ext->resolved,server));
    assert(strstr(ext->last_scan[IZ_EXTERNAL_PC],server));
    update_external_library(&b,&scan,"self",grid_down);
    assert(!strcmp(ext->items[ext->selected].folder,"Beta"));
    // Refresh can fail before the worker starts or partway through its first page.
    network_available=false;
    update_external_library(&b,&scan,"self",HidNpadButton_X);
    assert(!ext->job && !external_total(ext) && !ext->resolved[0] && !net_refs);
    assert(strstr(ext->last_scan[IZ_EXTERNAL_PC],"failed") && !strstr(ext->last_scan[IZ_EXTERNAL_PC],server));
    network_available=true;
    browse_error=ECONNRESET;
    update_external_library(&b,&scan,"self",HidNpadButton_X);
    finish(&b);
    assert(!external_total(ext) && !ext->resolved[0] && !net_refs && acquired==released);
    assert(strstr(ext->last_scan[IZ_EXTERNAL_PC],"failed"));
    browse_error=0;
    update_external_library(&b,&scan,"self",HidNpadButton_X);
    finish(&b);
    assert(ext->selected==1 && strstr(ext->last_scan[IZ_EXTERNAL_PC],server));
    strcpy(server,"192.0.2.2:38700");
    update_external_library(&b,&scan,"self",HidNpadButton_ZL);
    finish(&b);
    assert(launches==1 && begins==1 && !strcmp(last_prepare,"192.0.2.1:38700") && !strcmp(last_prepare,last_launch));
    assert(!strcmp(chosen.folder,"Beta"));
    b.dialog=b.layered_parent;
    external_select_source(&b,IZ_EXTERNAL_PC);
    finish(&b);
    assert(ext->selected==0 && !strcmp(ext->resolved,server));

    hold();
    update_external_library(&b,&scan,"self",HidNpadButton_ZL);
    wait_active();
    update_external_library(&b,&scan,"self",HidNpadButton_B);
    finish(&b);
    assert(launches==1 && begins==1 && b.dialog==DIALOG_EXTERNAL_SOURCES);
    external_select_source(&b,IZ_EXTERNAL_PC);
    finish(&b);
    begin_error=ENOTSUP;
    update_external_library(&b,&scan,"self",HidNpadButton_ZL);
    finish(&b);
    assert(launches==1 && begins==2 && strstr(ext->message,"prepared game folder"));
    prepare_error=EACCES;
    update_external_library(&b,&scan,"self",HidNpadButton_ZL);
    finish(&b);
    assert(begins==2 && strstr(ext->message,strerror(EACCES)));
    prepare_error=0;
    empty_folder=true;
    update_external_library(&b,&scan,"self",HidNpadButton_ZL);
    finish(&b);
    assert(begins==2 && strstr(ext->message,strerror(EIO)));

    browse_error=ENOTRECOVERABLE;
    external_select_source(&b,IZ_EXTERNAL_USB);
    finish(&b);
    assert(!ext->count && strstr(ext->message,"Close and reopen BreRun"));
    browse_error=EIO;
    external_select_source(&b,IZ_EXTERNAL_PC);
    finish(&b);
    assert(!ext->count && strstr(ext->message,strerror(EIO)));
    browse_error=0;
    empty_address=true;
    external_select_source(&b,IZ_EXTERNAL_PC);
    finish(&b);
    assert(!ext->count && !ext->resolved[0] && ext->message[0]);
    empty_address=false;
    for (thread_failure=1;thread_failure<=2;thread_failure++) {
        external_select_source(&b,IZ_EXTERNAL_PC);
        assert(!ext->job && !net_refs && acquired==released && ext->message[0]);
    }
    thread_failure=0;
    network_available=false;
    external_select_source(&b,IZ_EXTERNAL_PC);
    assert(!ext->job && !net_refs && acquired==released && ext->message[0]);
    network_available=true;
    strcpy(ext->pc_address,"192.0.2.11:33000");
    external_select_source(&b,IZ_EXTERNAL_PC);
    finish(&b);
    assert(!strcmp(ext->resolved,ext->pc_address));
    empty_folder=false;
    begin_error=0;
    unsigned before = prepare_calls;
    probe_error=ENOTSUP;
    ext->selected=1;
    update_external_library(&b,&scan,"self",HidNpadButton_Y);
    finish(&b);
    assert(options_reads==1 && options_open==1 && !ext->review && b.dialog==DIALOG_LAYERED);
    assert(b.layered_parent==DIALOG_EXTERNAL_GAMES && ext->selected==1 && b.layered_entry.switch2_edition);
    assert(!strcmp(b.layered_entry.title,"An Edition") && prepare_calls==before && launches==1);
    b.dialog=b.layered_parent;
    options_error=ESTALE;
    update_external_library(&b,&scan,"self",HidNpadButton_Y);
    finish(&b);
    assert(options_open==1 && b.dialog==DIALOG_EXTERNAL_GAMES && strstr(ext->message,"Open options") && ext->selected==1);
    hold();
    update_external_library(&b,&scan,"self",HidNpadButton_Y);
    wait_active();
    update_external_library(&b,&scan,"self",HidNpadButton_B);
    finish(&b);
    assert(options_open==1 && b.dialog==DIALOG_EXTERNAL_SOURCES && !net_refs && acquired==released);
    external_select_source(&b,IZ_EXTERNAL_PC);
    finish(&b);
    assert(ext->selected==1);
    options_error=0;
    update_external_library(&b,&scan,"self",HidNpadButton_ZL);
    finish(&b);
    assert(!ext->review && prepare_calls==before && strstr(ext->message,"protocol 14"));
    probe_error=0;
    b.layered.paths_grant=(IzPathHost){0};
    update_external_library(&b,&scan,"self",HidNpadButton_ZL);
    finish(&b);
    assert(ext->review && ext->review->needs_grant && prepare_calls==before);
    draw_external_library(&b);
    update_external_library(&b,&scan,"self",HidNpadButton_B);
    assert(!ext->review && !b.layered.paths_grant.pid && prepare_calls==before);
    update_external_library(&b,&scan,"self",HidNpadButton_ZL);
    finish(&b);
    host_pid++;
    update_external_library(&b,&scan,"self",HidNpadButton_A);
    finish(&b);
    assert(!ext->review && !b.layered.paths_grant.pid && prepare_calls==before && strstr(ext->message,"changed"));
    update_external_library(&b,&scan,"self",HidNpadButton_ZL);
    finish(&b);
    assert(ext->review && ext->review->needs_grant);
    prepare_error=ECANCELED;
    update_external_library(&b,&scan,"self",HidNpadButton_A);
    finish(&b);
    assert(!ext->review && !b.layered.paths_grant.pid && prepare_calls==before+1);
    b.layered.paths_grant=(IzPathHost){host_pid,14};
    prepare_error=ESTALE;
    update_external_library(&b,&scan,"self",HidNpadButton_ZL);
    finish(&b);
    assert(!ext->review && launches==1 && b.layered.paths_grant.pid==host_pid);
    assert(strstr(ext->message,"game files changed"));
    prepare_error=ENOTSUP;
    update_external_library(&b,&scan,"self",HidNpadButton_ZL);
    finish(&b);
    assert(!ext->review && launches==1 && b.layered.paths_grant.pid==host_pid);
    assert(strstr(ext->message,"prepared game folder"));
    prepare_error=0;
    sample=(IzExternalSpeed){.measured=true,.mib_per_sec=9.6,.link=IZ_EXT_LINK_UNKNOWN};
    assert(!external_slow(&sample,1) && external_slow(&sample,3));
    sample.mib_per_sec=9.0;
    update_external_library(&b,&scan,"self",HidNpadButton_ZL);
    finish(&b);
    assert(ext->review && launches==1 && strstr(ext->message,"unknown") && strstr(ext->message,"9.0 MiB/s"));
    draw_external_library(&b);
    assert(!update_external_library(&b,&scan,"self",HidNpadButton_X));
    update_external_library(&b,&scan,"self",HidNpadButton_B);
    assert(!ext->review && launches==1 && b.dialog==DIALOG_EXTERNAL_GAMES);
    sample=(IzExternalSpeed){.measured=false,.link=IZ_EXT_LINK_WIFI};
    update_external_library(&b,&scan,"self",HidNpadButton_ZL);
    finish(&b);
    assert(ext->review && launches==1 && strstr(ext->message,"Wi-Fi"));
    begin_error=ENOTSUP;
    update_external_library(&b,&scan,"self",HidNpadButton_A);
    assert(!ext->review && launches==1 && strstr(ext->message,"prepared game folder"));
    begin_error=0;
    update_external_library(&b,&scan,"self",HidNpadButton_ZL);
    finish(&b);
    update_external_library(&b,&scan,"self",HidNpadButton_A);
    assert(!ext->review && launches==2 && b.dialog==DIALOG_LAYERED);
    b.dialog=DIALOG_EXTERNAL_GAMES;
    hold();
    update_external_library(&b,&scan,"self",HidNpadButton_X);
    wait_active();
    external_close(ext);
    assert(acquired==released && !net_refs && created==closed);
    puts("External library: selection, refresh, endpoint binding, cancellation, launch errors and network ownership passed.");
    return 0;
}
