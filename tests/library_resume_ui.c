#include "boot.h"
#include "library_cache.h"
#include "archive_inventory.h"
#include "settings.h"
#include "layered/session.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "save_backup.h"
typedef IzLibraryEntry Entry;
typedef uint64_t u64;
enum { VIEW_LIBRARY, VIEW_FILES, VIEW_SAVES };
enum { DIALOG_NONE, DIALOG_LAUNCH_ERROR, DIALOG_DELETE, DIALOG_OPTIONS, DIALOG_ARCHIVES, DIALOG_LAYERED_WAIT, DIALOG_LAYERED,
       DIALOG_GAME_LOG, DIALOG_NUP_PREPARE, DIALOG_EXTERNAL_SOURCES, DIALOG_DIAGNOSTICS, DIALOG_SAVE_BACKUP };
enum { HidNpadButton_A=1, HidNpadButton_B=2, HidNpadButton_X=4, HidNpadButton_Y=8,
       HidNpadButton_Minus=16, HidNpadButton_L=32, HidNpadButton_R=64, HidNpadButton_Left=128,
       HidNpadButton_Right=256, HidNpadButton_StickLLeft=512, HidNpadButton_StickLRight=1024,
       grid_up=2048, grid_down=4096 };
#include "grid_sizes.inc"
typedef struct {
    Entry *items;
    size_t count, capacity, selected, first, library_column, cover_warm;
    uint64_t scroll_started, cache_generation;
    double scroll, scroll_to, scroll_from;
    int view, dialog, host_platform, save_return_view;
    bool library_cache_filtered, library_scan_complete, shortcuts_refresh_pending, restore_game, exit_requested, scanning, switch_saves_active, show_all;
    char path[512], save_path[512], save_root[512], cache_dir[512], return_game[512];
    char notice[256], switch_keys[512];
    const char *self;
    IzLaunchError launch_error;
    IzLibraryFocus launch_focus;
    uint64_t return_member;
    size_t *archive_indices, archive_count, archive_cursor, archive_excluded_count;
    IzArchiveExcluded *archive_excluded;
    bool archive_return, content_catalog;
    unsigned game_option;
    bool profile_picker_returned, shortcut_launch, options_from_layered, direct_launch_retry, direct_retry_has_profile, direct_error_log;
    uint64_t direct_retry_profile[2];
    Entry options_game;
    bool recovery_retry,card_ready,backup_queued;
    struct { bool wanted;Entry key; } card;
    struct { bool offer_import;char accounts[128]; } card_details;
    IzDirectBackups direct_backups;
    uint64_t import_offered[32];
    unsigned import_offer_next;
    unsigned diagnostic;
    char diagnostic_nup[512];
    int layered_parent, profile_launch_return;
    Entry layered_entry;
    IzLayeredSession layered;
    struct { bool refresh_donors, active; } layered_options;
    struct { Entry entry; bool settings_only; unsigned settings_section; char path[512]; } layered_work;
} Browser;
typedef struct { void *coordinator; } Scan;
static const char sd_root[] = "sdmc:/";
static bool launch_accepted;
static unsigned picker_calls, queue_calls, donor_opens, picker_mode, chosen_profiles;
static bool cached_profile = true;
typedef struct { uint64_t uid[2]; } AccountUid;
typedef struct { unsigned mode; } PselUiSettings;
typedef int Result;
typedef int s32;
enum { AccountServiceType_Application };
static int local_users, account_opens;
static Result accountInitialize(int mode) { assert(mode==AccountServiceType_Application); ++account_opens; return 0; }
static void accountExit(void) { assert(account_opens==1); --account_opens; }
static Result accountListAllUsers(AccountUid *users, int capacity, int *n) {
    assert(capacity==8 && account_opens==1);
    *n=local_users;
    users[0]=(AccountUid){{7,42}};
    return local_users<0;
}
bool iz_confirm_launch_profile(const uint64_t profile[2]) { return profile[0]==7 && profile[1]==42; }
enum { PselUiMode_UserSelector, LAYERED_OPEN = 10, GAME_OPTION_MODS, NUP_INTENT_PLAY, DIAG_LAUNCH_LOG };
#define R_SUCCEEDED(rc) (!(rc))
#define R_FAILED(rc) ((rc) != 0)
static bool accountUidIsValid(const AccountUid *user) { return user->uid[0] || user->uid[1]; }
static Result pselUiCreate(PselUiSettings *picker, unsigned mode) {
    picker->mode = mode;
    return picker_mode == 3;
}
static Result pselUiShow(PselUiSettings *picker, AccountUid *user) {
    assert(picker->mode == PselUiMode_UserSelector);
    ++picker_calls;
    if (picker_mode == 1) return 1;
    if (picker_mode != 2) *user = (AccountUid){{7, 42}};
    return 0;
}
bool iz_cached_launch_profile(uint64_t profile[2]) {
    profile[0] = cached_profile ? 7 : 0;
    profile[1] = cached_profile ? 42 : 0;
    return cached_profile;
}
static int startup_account = -1;
int iz_probe_startup_account(const char *path) { assert(path && *path); return startup_account; }
static char scheduled[512];
bool iz_queue_game(const char *self, const char *path, uint64_t title, const uint64_t profile[2], IzLaunchError *error) {
    assert(self && title && error);
    ++queue_calls;
    if (profile) {
        assert(profile[0] == 7 && profile[1] == 42);
        ++chosen_profiles;
    }
    snprintf(scheduled, sizeof scheduled, "%s", path);
    return launch_accepted;
}
void iz_log_launch_error(const char *self, IzLaunchError *error) { assert(self && error && !launch_accepted); }
static void show_switch2_host_required(Browser *b, const char *name) { (void)b; (void)name; abort(); }
static const char *display_name(const Entry *entry);
static bool game_is_switch2(const Entry *entry);
static bool queue_direct(Browser *, const char *, const char *, uint64_t, const uint64_t[2]);
static void open_layered(Browser *, const char *, const char *, const Entry *, bool);
void iz_layered_open(IzLayeredSession *l, const char *app, const char *path, const char *name,
                     uint64_t id, bool archive, bool direct, bool nsz) {
    (void)app; (void)name;
    assert(!archive && direct && !nsz);
    *l = (IzLayeredSession){.id=id, .direct=true};
    snprintf(l->path, sizeof l->path, "%s", path);
}
static void start_layered_work(Browser *b, const char *app, int action) {
    assert(app && action == LAYERED_OPEN && b->layered_work.entry.switch1);
    ++donor_opens;
    b->dialog = DIALOG_LAYERED_WAIT;
}
void iz_layered_preview(IzLayeredSession *l) { (void)l; abort(); }
static void open_selected_layered_section(Browser *b, const char *app) { (void)b; (void)app; abort(); }
static void layered_request_start(Browser *b, const char *app) { (void)b; (void)app; abort(); }
#define back(...) abort()
#define switch_view(...) abort()
#define open_game_options(...) abort()
#define open_diagnostics(...) abort()
static void scan_begin(Browser *b, Scan *scan) { assert(scan); b->scanning = true; }
static void invalidate_library_scan(void *work) { (void)work; }

static void open_nup_prepare(Browser *b, unsigned intent) {
    assert(intent==NUP_INTENT_PLAY && b->options_game.nup);
    b->dialog = DIALOG_NUP_PREPARE;
}
static void open_diagnostic_log(Browser *b, const char *app, const Entry *game) {
    assert(app && game == &b->options_game);
    b->dialog = DIALOG_GAME_LOG;
}

#include "resume_controller.inc"

static const char *target = "Games/Separate copy/game.nup";
static const char *twin = "Games/Original/game.nup";
static const char *self = "sdmc:/switch/nx2-brerun/nx2-brerun.nro";
static Scan scan;

// The worker publishes the final sorted array on the controller thread. Give it
// known snapshots here so a keypress can occur at exactly the publication edge.
static Browser catalog(size_t count, bool include_target, const char *target_title) {
    Browser disk = {.count=count, .capacity=count, .items=calloc(count, sizeof(Entry)), .library_scan_complete=true};
    assert(count >= 2 && disk.items);
    for (size_t i = 0; i < count; ++i) {
        Entry *e = &disk.items[i];
        e->nup = true;
        e->bytes = 16384;
        e->source_key = e->art_key = i + 1;
        e->title_id = UINT64_C(0x0400000000010000) + i * 0x1000;
        snprintf(e->name, sizeof e->name, "Games/card-%02zu.nup", i);
        snprintf(e->title, sizeof e->title, "Card %02zu", i);
    }
    snprintf(disk.items[0].name, sizeof disk.items[0].name, "%s", twin);
    if (include_target) {
        Entry *e = &disk.items[count-1];
        e->title_id = disk.items[0].title_id;
        snprintf(e->name, sizeof e->name, "%s", target);
        snprintf(e->title, sizeof e->title, "%s", target_title);
    }
    qsort(disk.items, disk.count, sizeof(Entry), entry_order);
    return disk;
}
static void expect_selection(const Browser *b, const char *expected) {
    assert(b->selected < b->count);
    if (strcmp(b->items[b->selected].name, expected)) {
        fprintf(stderr, "Expected focus on %s, selected %s at row %zu of %zu.\n",
                expected, b->items[b->selected].name, b->selected, b->count);
        abort();
    }
    assert(b->library_column == b->selected % GAME_COLUMNS);
    assert(b->first == b->selected / GAME_COLUMNS * GAME_COLUMNS);
}
static void publish(Browser *b, Browser disk) {
    apply_library_scan(b, &disk);
    b->scanning = false;
    free(disk.items);
    free(disk.archive_excluded);
}
static void write_index(const char *dir, Browser disk) {
    uint64_t generation = 0;
    assert(iz_library_cache_write(dir, disk.items, disk.count, &generation));
    free(disk.items);
}
static void expect_saved_focus(const char *dir, const char *path, uint32_t offset) {
    IzLibraryFocus saved = {0};
    assert(iz_library_focus_read(dir, &saved));
    assert(!strcmp(saved.path, path) && saved.offset == offset);
}
static Browser reopen(void) {
    Browser b = {.view=VIEW_LIBRARY, .host_platform=IZ_HOST_SWITCH1, .self=self};
    Entry one={.title_id=UINT64_C(0x0100000000300000),.nup=true};
    assert(!game_is_switch2(&one) && !host_blocks_game(&b,&one));
    one.switch2_edition=true;
    assert(game_is_switch2(&one) && host_blocks_game(&b,&one));
    one.switch2_edition=false;
    one.title_id=UINT64_C(0x0400000000300000);
    assert(host_blocks_game(&b,&one));
    b.host_platform=IZ_HOST_SWITCH2;
    assert(!host_blocks_game(&b,&one));
    startup_library(&b);
    return b;
}

int main(int argc, char **argv) {
    assert(argc == 2);
    Browser b = reopen();
    assert(!b.count && !strcmp(b.cache_dir, argv[1]));
    char cache[512];
    strcpy(cache, b.cache_dir);
    publish(&b, catalog(20, true, "Last card"));
    const Entry *choice = find_game(b.items, b.count, target);
    assert(choice && choice == b.items + 19);
    for (size_t i = 0; i < 19; ++i)
        assert(browse(&b, &scan, self, HidNpadButton_Right));
    expect_selection(&b, target);
    update_grid_scroll(&b, 100000000);
    update_grid_scroll(&b, 200000000);
    const double original_margin = TILE_STRIDE * (b.selected / GAME_COLUMNS) - b.scroll;
    assert(original_margin > 0 && b.scroll == b.scroll_to);
    launch_accepted = true;
    assert(!browse(&b, &scan, self, HidNpadButton_A) && b.exit_requested);
    assert(!strcmp(scheduled, "sdmc:/Games/Separate copy/game.nup"));
    expect_saved_focus(cache, target, (uint32_t)original_margin);
    free(b.items);

    Browser overlay = reopen();
    publish(&overlay, catalog(20, true, "Last card"));
    open_archives(&overlay);
    overlay.archive_cursor = iz_archive_inventory_find(overlay.items,overlay.count,
        overlay.archive_excluded,overlay.archive_excluded_count,overlay.archive_indices,
        overlay.archive_count,target,0);
    publish(&overlay, catalog(25, true, "AAAA"));
    const IzArchiveExcluded *excluded;
    assert(!strcmp(archive_entry(&overlay,overlay.archive_cursor,&excluded)->name,target) && !excluded);
    free(overlay.archive_indices);
    free(overlay.items);

    // Reopen with a changed order and a second copy with the same title ID.
    write_index(cache, catalog(20, true, "Card 13X"));
    b = reopen();
    expect_selection(&b, target);
    assert(b.selected != 19 && b.selected >= GAME_COLUMNS * GAME_ROWS);
    update_grid_scroll(&b, 100000000);
    assert(b.scroll == b.scroll_to && b.scroll > 0);
    const double focus_top = (double)(b.selected / GAME_COLUMNS) * TILE_STRIDE;
    assert(focus_top - b.scroll == original_margin);
    assert(b.scroll <= focus_top && focus_top + TILE_HEIGHT <= b.scroll + GRID_BOTTOM - GRID_Y);
    // A rescan changing title order still leaves the same file selected.
    publish(&b, catalog(25, true, "AAAA"));
    expect_selection(&b, target);
    assert(b.selected == 0);
    // An unsuccessful launch of the other copy must preserve the previous accepted target.
    assert(browse(&b, &scan, self, HidNpadButton_Right));
    expect_selection(&b, twin);
    launch_accepted = false;
    assert(browse(&b, &scan, self, HidNpadButton_A) && !b.exit_requested && b.dialog == DIALOG_LAUNCH_ERROR);
    expect_saved_focus(cache, target, (uint32_t)original_margin);

    // Inspect unfinished work leaves the old options origin behind when it
    // returns to Files. An error opening another game must not revive it.
    b.dialog = DIALOG_NONE;
    b.options_from_layered = true;
    assert(browse(&b, &scan, self, HidNpadButton_A) && b.dialog == DIALOG_LAUNCH_ERROR);
    assert(!update_launch_error(&b, self, 0) && b.dialog == DIALOG_LAUNCH_ERROR);
    assert(update_launch_error(&b, self, HidNpadButton_B) && b.dialog == DIALOG_NONE);
    const Entry intact = b.items[b.selected];
    b.items[b.selected].incomplete = true;
    b.options_from_layered = true;
    assert(browse(&b, &scan, self, HidNpadButton_A) && b.dialog == DIALOG_LAUNCH_ERROR);
    assert(update_launch_error(&b, self, HidNpadButton_A) && b.dialog == DIALOG_NONE);
    b.items[b.selected] = intact;

    // A failed direct request issued from a dialog returns to that exact
    // dialog, without guessing from options opened for an earlier title.
    const int parents[] = {DIALOG_LAYERED, DIALOG_OPTIONS, DIALOG_NUP_PREPARE, DIALOG_GAME_LOG};
    for (size_t i = 0; i < sizeof parents / sizeof *parents; ++i) {
        b.dialog = parents[i];
        assert(!queue_direct(&b, self, "sdmc:/Games/retry.nup", intact.title_id, NULL));
        assert(b.dialog == DIALOG_LAUNCH_ERROR && !b.exit_requested);
        assert(update_launch_error(&b, self, HidNpadButton_B) && b.dialog == parents[i]);
    }
    puts("Launch errors return to the originating screen; a fresh game ignores previous options context.");
    free(b.items);

    // The target may be absent from the startup index, but present in the later scan.
    write_index(cache, catalog(8, false, ""));
    b = reopen();
    assert(b.count == 8);
    Browser partial = catalog(4, false, "");
    partial.library_scan_complete = false;
    publish(&b, partial);
    expect_selection(&b, twin);
    publish(&b, catalog(20, true, "Z"));
    expect_selection(&b, target);
    free(b.items);

    // Publish the worker result only after the user deliberately moves to another visible card.
    b = reopen();
    assert(b.count == 8);
    b.scanning = true;
    assert(browse(&b, &scan, self, HidNpadButton_Right));
    char manual[512];
    strcpy(manual, b.items[b.selected].name);
    assert(strcmp(manual, target) && strcmp(manual, twin));
    publish(&b, catalog(20, true, "AAAA"));
    expect_selection(&b, manual);
    expect_saved_focus(cache, target, (uint32_t)original_margin);
    free(b.items);

    char index[544];
    snprintf(index, sizeof index, "%s/index.1", cache);
    assert(!unlink(index));
    b = reopen();
    assert(!b.count);
    assert(browse(&b, &scan, self, HidNpadButton_Right)); // no card to move to yet
    publish(&b, catalog(20, true, "Z"));
    expect_selection(&b, target);
    free(b.items);

    b = reopen();
    publish(&b, catalog(8, false, ""));
    assert(b.count == 8);
    expect_selection(&b, twin);
    publish(&b, catalog(20, true, "AAAA")); // the first complete scan ended the startup search
    expect_selection(&b, twin);
    assert(browse(&b, &scan, self, HidNpadButton_Right));
    expect_selection(&b, "Games/card-01.nup");
    free(b.items);
    // A direct launch from Files resolves the library-relative path. Files outside
    // the catalog roots can run without replacing the last recoverable selection.
    b = reopen();
    b.view = VIEW_FILES;
    b.items = calloc(1, sizeof(Entry));
    assert(b.items);
    b.count = b.capacity = 1;
    b.items[0].nup = true;
    b.items[0].title_id = UINT64_C(0x0400000000010000);
    strcpy(b.items[0].name, "game.nup");
    strcpy(b.path, "sdmc:/Games/Original");
    launch_accepted = true;
    assert(!browse(&b, &scan, self, HidNpadButton_A) && b.exit_requested);
    expect_saved_focus(cache, twin, 0);
    b.exit_requested = false;
    strcpy(b.path, "sdmc:/Outside");
    assert(!browse(&b, &scan, self, HidNpadButton_A) && b.exit_requested);
    expect_saved_focus(cache, twin, 0);
    free(b.items);
    b = reopen();
    publish(&b, catalog(20, true, "AAAA"));
    expect_selection(&b, twin);
    free(b.items);
    assert(chosen_profiles == queue_calls && !picker_calls);

    {
        Entry title={.title_id=UINT64_C(0x0400000000010000),.nup=true,.name="Games/test.nup"};
        Browser fresh={.view=VIEW_LIBRARY,.card_ready=true,.recovery_retry=true};
        fresh.card.wanted=true;
        fresh.card.key=title;
        fresh.card_details.offer_import=true;
        assert(!offer_layered_copy(&fresh,&title));
        fresh.recovery_retry=false;
        ++fresh.card.key.source_key;
        assert(!offer_layered_copy(&fresh,&title));
        fresh.card.key=title;
        assert(offer_layered_copy(&fresh,&title) && fresh.backup_queued && fresh.direct_backups.offer);
        fresh.backup_queued=false;
        fresh.card_details.offer_import=true;
        assert(!offer_layered_copy(&fresh,&title));
    }
    // Execute the actual RomFS open -> direct queue -> library return path.
    // Before the fix it kept browsing with exit_requested and next-load armed.
    Entry games[2] = {
        {.loose=true, .title_id=UINT64_C(0x0400000000010000)},
        {.switch1=true, .title_id=UINT64_C(0x010013c00e930000)}
    };
    strcpy(games[0].name, "Games/Original/RomFS");
    strcpy(games[1].name, "Games/Switch1/game.nsz");
    for (unsigned kind = 0; kind < 2; ++kind) {
        games[0].nup = kind;
        games[0].loose = !kind;
        for (unsigned mode = 0; mode < 4; ++mode) {
            b = (Browser){.view=VIEW_LIBRARY, .host_platform=IZ_HOST_SWITCH2,
                          .count=2, .items=games, .self=self};
            strcpy(b.cache_dir, cache);
            cached_profile = false;
            picker_mode = mode;
            unsigned before_queue = queue_calls, before_donor = donor_opens;
            bool keep_browsing = browse(&b, &scan, self, HidNpadButton_A);
            if (!mode) {
                assert(!keep_browsing && b.exit_requested && queue_calls == before_queue + 1);
                assert(donor_opens == before_donor);
                assert(!strcmp(scheduled, "sdmc:/Games/Original/RomFS"));
            } else {
                assert(keep_browsing && !b.exit_requested && queue_calls == before_queue);
                assert(b.profile_picker_returned == (mode != 3));
                b.selected = 1;
                assert(browse(&b, &scan, self, HidNpadButton_A));
                assert(b.dialog == DIALOG_LAYERED_WAIT && !b.exit_requested);
                assert(donor_opens == before_donor + 1 && queue_calls == before_queue);
                assert(!strcmp(b.layered_work.path, "sdmc:/Games/Switch1/game.nsz"));
            }
        }
    }
    // A cached profile keeps ordinary launch free of another selection dialog.
    b = (Browser){.view=VIEW_LIBRARY, .host_platform=IZ_HOST_SWITCH2, .count=2, .items=games};
    strcpy(b.cache_dir, cache);
    games[0].nup = false; games[0].loose = true;
    cached_profile = true;
    unsigned picks_before = picker_calls;
    assert(!browse(&b, &scan, self, HidNpadButton_A) && b.exit_requested);
    assert(picker_calls == picks_before);
    // A cached launcher user cannot choose for another player on a shared console.
    b.shortcut_launch=true;
    picker_mode=0;
    for (local_users=-1; local_users<=2; ++local_users) {
        b.exit_requested=false;
        const unsigned calls=picker_calls;
        assert(queue_direct(&b,self,"sdmc:/Games/shared.nup",games[0].title_id,NULL));
        assert(!account_opens && picker_calls==calls+(local_users!=1));
    }
    picker_mode=2;
    b.exit_requested=false;
    const unsigned before_cancel=queue_calls;
    assert(!queue_direct(&b,self,"sdmc:/Games/shared.nup",games[0].title_id,NULL));
    assert(!b.exit_requested && before_cancel==queue_calls && !account_opens);
    puts("Shortcut profiles passed for single, multiple, absent, unreadable and canceled selection.");
    // Games that select their own user must not open another profile picker.
    startup_account = 0;
    cached_profile = false;
    picker_mode = 3;
    const unsigned before_picker = picker_calls, before_profiles = chosen_profiles;
    b.exit_requested = false;
    assert(queue_direct(&b, self, "sdmc:/Games/self-select.nup", games[0].title_id, NULL));
    assert(picker_calls == before_picker && chosen_profiles == before_profiles);
    puts("Direct RomFS/NUP exit immediately; absent profile selects before queue; cancel leaves Switch 1 donor opening independent.");
    assert(!iz_library_game_path("Games/a.parts.brerun-pending/a.nup.001"));
    assert(iz_library_game_path("Games/a.parts/a.nup.001"));
    Browser multi = {.view=VIEW_LIBRARY, .count=2, .selected=1, .items=calloc(2,sizeof(Entry))};
    assert(multi.items);
    for (unsigned i=0; i<2; ++i) {
        multi.items[i]=(Entry){.switch1=true,.collection=true,.arm32=(i==1),.bytes=8192,
                             .title_id=UINT64_C(0x0100000000010000)+i*65536};
        strcpy(multi.items[i].name,"Games/collection.xci");
        snprintf(multi.items[i].title,sizeof multi.items[i].title,"Game %u",i);
    }
    strcpy(multi.cache_dir,cache);
    remember_launch_focus(&multi, "sdmc:/Games/collection.xci");
    write_index(cache,multi);
    b=reopen();
    assert(!b.items[0].arm32 && b.items[b.selected].arm32);
    assert(b.count==2 && b.items[b.selected].collection && b.items[b.selected].title_id==UINT64_C(0x0100000000020000));
    Browser reordered={.count=2,.items=calloc(2,sizeof(Entry)),.library_scan_complete=true};
    assert(reordered.items);
    reordered.items[0]=b.items[1];reordered.items[1]=b.items[0];
    publish(&b,reordered);
    assert(b.items[b.selected].title_id==UINT64_C(0x0100000000020000));
    free(b.items);
    puts("Multi-game XCI: focus follows the selected Title ID through restart and reordering.");
    return 0;
}
