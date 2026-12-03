#include "boot.h"
#include "library_cache.h"
#include "archive_inventory.h"
#include "settings.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

typedef IzLibraryEntry Entry;
typedef uint64_t u64;
enum { VIEW_LIBRARY, VIEW_FILES, VIEW_SAVES };
enum { DIALOG_NONE, DIALOG_LAUNCH_ERROR, DIALOG_DELETE, DIALOG_OPTIONS, DIALOG_ARCHIVES };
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
    bool library_cache_filtered, library_scan_complete, restore_game, exit_requested, scanning, switch_saves_active, show_all;
    char path[512], save_path[512], save_root[512], cache_dir[512], return_game[512];
    char notice[256], switch_keys[512];
    const char *self;
    IzLaunchError launch_error;
    IzLibraryFocus launch_focus;
    size_t *archive_indices, archive_count, archive_cursor, archive_excluded_count;
    IzArchiveExcluded *archive_excluded;
    bool archive_return;
} Browser;
typedef struct { void *coordinator; } Scan;
static const char sd_root[] = "sdmc:/";
static bool launch_accepted;
static char scheduled[512];
bool iz_queue_game(const char *self, const char *path, uint64_t title, const uint64_t profile[2], IzLaunchError *error) {
    assert(self && title && error && !profile);
    snprintf(scheduled, sizeof scheduled, "%s", path);
    return launch_accepted;
}
void iz_log_launch_error(const char *self, IzLaunchError *error) { assert(self && error && !launch_accepted); }
static void show_switch2_host_required(Browser *b, const char *name) { (void)b; (void)name; abort(); }
#define open_layered(...) abort()
#define back(...) abort()
#define switch_view(...) abort()
#define open_game_options(...) abort()
#define open_diagnostics(...) abort()
static void scan_begin(Browser *b, Scan *scan) { assert(scan); b->scanning = true; }
static void invalidate_library_scan(void *work) { (void)work; }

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
    Browser b = {.view=VIEW_LIBRARY, .host_platform=IZ_HOST_SWITCH2, .self=self};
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
    return 0;
}
