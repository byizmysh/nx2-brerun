"""Drive the two real game options pages with host render and service spies."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
browser = (repo / 'src/browser.c').read_text()
layered = (repo / 'src/layered/input.inc').read_text()


def portion(source, first, after):
    start = source.index(first)
    return source[start:source.index(after, start)]


code = r'''
#define _POSIX_C_SOURCE 200809L
#include <inttypes.h>
#include <openssl/sha.h>
#include "shortcut_catalog.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "diagnostic_log.h"
#include "display_text.h"
#include <time.h>
#include "direct_crash_paths.h"
#include "library_cache.h"
#include "launch_error.h"
#include "layered/session.h"
#include "switch_archive.h"
#include "sd_image_name.h"
#include "ui_labels.h"
typedef IzLibraryEntry Entry;
typedef uint64_t u64;
typedef struct { int x, y; } HidAnalogStickState;
enum {
    HidNpadButton_Left = 1, HidNpadButton_Right = 2,
    HidNpadButton_Up = 4, HidNpadButton_Down = 8,
    HidNpadButton_StickLUp = 16, HidNpadButton_StickLDown = 32,
    HidNpadButton_AnyLeft = 1 | 64 | 128, HidNpadButton_AnyRight = 2 | 256 | 512,
    HidNpadButton_AnyUp = 4 | 16 | 1024, HidNpadButton_AnyDown = 8 | 32 | 2048,
    HidNpadButton_A = 4096, HidNpadButton_B = 8192,
    HidNpadButton_X = 16384, HidNpadButton_Y = 32768, HidNpadButton_L = 65536, HidNpadButton_R = 131072,
    HidNpadButton_StickLLeft = 64, HidNpadButton_StickLRight = 256, HidNpadButton_ZL=262144
};
#include "grid_navigation.h"
#include "save_backup.h"
'''
code += portion((repo / 'src/play_tests.h').read_text(), '#define BR_TEST_FILE', 'static inline bool br_test_valid(')
code += portion(browser, 'enum { WIDTH =', 'enum { DIAG_IMAGE')
code += portion(browser, 'enum { DIAG_IMAGE', 'static const char *const diagnostic_labels')
code += portion(browser, 'static const char *const diagnostic_labels', '#define IZ_SCAN_LOG')
code += portion((repo / 'src/menu_icons_data.h').read_text(), 'typedef enum {', 'static const unsigned char')
code += portion((repo/'src/library_advice.inc').read_text(), 'static const char *br_report_format(', 'static const char *br_card_report(')
code += r'''
typedef struct {
    Dialog dialog, layered_parent, profile_launch_return, host_dialog_return, content_return;
    View view;
    enum { IZ_HOST_UNKNOWN, IZ_HOST_SWITCH1, IZ_HOST_SWITCH2 } host_platform;
    unsigned game_option, game_setting, history_job, history_target, diagnostic;
    size_t count, selected, log_first, log_column;
    Entry *items;
    IzDirectBackups direct_backups;
    bool storage_scan,storage_verifying,storage_confirm,storage_review;
    bool content_from_library, recovery_retry, recovery_log_shortcut, options_from_layered, game_options_tools, backup_queued, exit_requested, archive_return, content_catalog;
    bool history_policy, history_menu, history_details;
    bool profile_picker_returned, host_blocked, log_profile_retry, layered_recovery_tools;
    bool direct_launch_retry, direct_retry_has_profile, direct_error_log;
    uint64_t direct_retry_profile[2];
    IzLaunchError launch_error;
    uint64_t host_program_id;
    bool test_layered, diagnostic_ok;
    unsigned test_stage;
    char diagnostic_nup[512];
    const char *profile_status, *diagnostic_status;
    char path[512], save_path[512];
    char log_path[512], log_export_folder[512], log_export_name[IZ_LOG_EXPORT_NAME_CAP];
    IzDiagnosticLog log;
    struct { uint64_t game; } return_snapshot;
    Entry options_game, layered_entry;
    struct { char version[64], dlc[64], mods[64], ips[64]; } content_tags;
    struct { bool dlc_enabled; } settings;
    bool settings_error, nup_dlc_unreadable, dlc_loaded, dlc_enabled, dlc_write_failed;
    unsigned global_setting;
    struct { bool layered1,iz2s_all,route_error; } original_global_settings;
    bool library_scan_complete;
    char shortcut_status[112], cache_dir[512], switch_keys[512];
    bool iz2s_menu, shortcut_published, shortcut_notify; unsigned shortcut_rule; char shortcut_feedback[128];
    IzShortcuts *detail_list;
    uint64_t details_due;
    IzLayeredSession layered;
    struct { Entry entry; bool settings_only; unsigned settings_section; char path[512]; } layered_work;
'''
code += portion(browser, '    struct {\n        IzLayeredPage page,', '    LayeredWork layered_work;')
code += r'''
} Browser;
static unsigned global_inputs;
static void update_global_settings(Browser *b, u64 keys) { (void)b; (void)keys; ++global_inputs; }
static void open_home_catalog(Browser *b, const char *self) { (void)b; (void)self; ++global_inputs; }
static void update_game_settings(Browser *b, const char *self, u64 keys) { (void)b; (void)self; (void)keys; abort(); }
#define IZ_NUP_VERSION "1.0.0-19"
#define IZ_DIRECT_ENGINE
static int direct1_calls;
static void start_direct1(Browser *b,const char *self) { (void)b; (void)self; ++direct1_calls; }
#define sha256CalculateHash(dst,src,len) SHA256((const unsigned char *)(src),len,dst)
bool iz_library_cover_read(const char *dir, uint64_t key, Cover *cover) {
    (void)dir;
    if (!key) return false;
    *cover = (Cover){.pixels = calloc(4, 1), .width = 1, .height = 1};
    return true;
}
void cover_clear(Cover *cover) { free(cover->pixels); }
static bool read_game_cover(const char *k, const Entry *game, const char *path, Cover *cover) {
    (void)k; (void)game; (void)path; (void)cover; return false;
}
typedef struct { int unused; } Scan;
enum { HISTORY_NO_ACTION, LAYERED_OPEN, LAYERED_DONORS, LAYERED_MOD_SETS };
static const char sd_root[] = "sdmc:/";
static const char app[] = "sdmc:/switch/nx2-brerun/nx2-brerun.nro";
#define IZ_NUP_TITLE "NX2 BreRun"
static unsigned open_calls, donor_refreshes, old_runtime, erase_image, erase_saves;
static unsigned launch_method, direct_calls, preview_calls;
static bool direct_error;
static unsigned picker_calls, picker_mode, chosen_calls, host_warning;
static unsigned hint_checks, report_exports, snapshots;
static const char *report_shortcuts[5];
static size_t report_shortcut_count;
typedef struct { uint64_t uid[2]; } AccountUid;
typedef int Result;
typedef struct { unsigned mode; } PselUiSettings;
enum { PselUiMode_UserSelector };
#define R_SUCCEEDED(result) (!(result))
#define R_FAILED(result) ((result) != 0)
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
static bool host_blocks_game(const Browser *b, const Entry *game) {
    (void)game;
    return b->host_blocked;
}
static void show_switch2_host_required(Browser *b, const char *name) {
    assert(*name);
    ++host_warning;
    b->host_dialog_return = b->dialog;
    b->dialog = DIALOG_HOST_REQUIRED;
}

bool iz_diagnostic_profile_failure(const IzDiagnosticLog *log) {
    ++hint_checks;
    return log->text && !strcmp(log->text, "recognized report");
}

static bool return_from_recovery_tool(Browser *b) {
    assert(!b->layered_recovery_tools);
    return false;
}

static unsigned store_calls, view_calls;
static bool store_fails;
static char recorded_test[BR_TEST_ROW];
static uint64_t expected_test_title=0x0400000000000002ULL;
static bool br_test_store(const char *self, const char *row) {
    ++store_calls;
    assert(!strcmp(self,app) && strlen(row)<sizeof recorded_test);
    strcpy(recorded_test,row);
    return !store_fails;
}
static bool br_test_view(const char *self, uint64_t title, IzDiagnosticLog *view) {
    assert(!strcmp(self,app) && title==expected_test_title && view);
    ++view_calls;
    return true;
}

static void open_return_snapshot(Browser *b) {
    assert(b->return_snapshot.game);
    ++snapshots;
    b->dialog = DIALOG_RETURN_SNAPSHOT;
}

static int shortcut(int x, const char *key, const char *label) {
    static const char *const keys[] = {"B", "X", "Y", "L / R", "A"};
    assert(report_shortcut_count < sizeof keys / sizeof *keys && !strcmp(key, keys[report_shortcut_count]));
    report_shortcuts[report_shortcut_count++] = label;
    return x + 1;
}

static bool iz_app_data_path(const char *self, const char *leaf, char *out, size_t capacity) {
    assert(!strcmp(self, app) && !strcmp(leaf, IZ_LOG_EXPORT_DIRECTORY));
    return snprintf(out, capacity, "sdmc:/%s", leaf) < (int)capacity;
}

bool iz_export_diagnostic_view(const IzDiagnosticLog *log, const char *directory, const char *title,
                               const char *kind, char name[IZ_LOG_EXPORT_NAME_CAP]) {
    (void)log; (void)directory; (void)title; (void)kind; (void)name;
    abort();
}

bool iz_export_diagnostic_log(const char *source, const char *directory, const char *title,
                              const char *kind, char name[IZ_LOG_EXPORT_NAME_CAP]) {
    assert(!strcmp(source, "sdmc:/nup-0400486024dec000/crash.txt"));
    assert(!strcmp(directory, "sdmc:/" IZ_LOG_EXPORT_DIRECTORY));
    assert(!strcmp(title, "Title") && !strcmp(kind, "Loader crash report"));
    ++report_exports;
    strcpy(name, "crash.txt");
    return true;
}

IzArchiveKind iz_archive_kind(const char *path, size_t *length) {
    const char *part = strstr(path, ".nsz");
    IzArchiveKind kind = IZ_ARCHIVE_NSZ;
    if (!part) { part = strstr(path, ".nsp"); kind = IZ_ARCHIVE_NSP; }
    if (!part) { part = strstr(path, ".xci"); kind = IZ_ARCHIVE_XCI; }
    if (!part) return IZ_ARCHIVE_NONE;
    if (length) *length = (size_t)(part - path) + 4;
    return kind;
}

bool iz_archive_first(const char *path) { size_t n; return iz_archive_kind(path,&n) && (!path[n] || !strcmp(path+n,".001")); }
bool iz_library_update_file(const char *path) { return strstr(path, ".update.") != NULL; }
int iz_modsets_count(void) { return 0; }

static void start_layered_work(Browser *b, const char *self, int action) {
    assert(!strcmp(self, app));
    if (action == LAYERED_DONORS) {
        ++donor_refreshes;
        assert(b->layered.screen == IZ_LFS_CHOOSE_DONOR);
    } else if (action == LAYERED_MOD_SETS) {
        b->dialog = DIALOG_LAYERED;
        b->layered.mods_loaded = true;
    } else {
        assert(action == LAYERED_OPEN);
        ++open_calls;
        assert(b->layered_work.settings_only || b->layered_work.entry.switch1 || (b->layered_work.entry.layered_only && b->layered_work.entry.loose));
        b->dialog = DIALOG_LAYERED_WAIT;
    }
}

static void open_archives(Browser *b) { b->dialog = DIALOG_ARCHIVES; }

void iz_layered_open(IzLayeredSession *l, const char *self, const char *path, const char *name,
                     uint64_t title, bool archive, bool allow_direct, bool from_nsz) {
    assert(!strcmp(self, app) && (!*path || !strncmp(path, sd_root, strlen(sd_root))));
    assert(*name && title && !from_nsz);
    ++open_calls;
    *l = (IzLayeredSession){
        .id = title, .screen = IZ_LFS_SETTINGS, .archive = archive, .direct = allow_direct,
        .settings = {.method = launch_method, .ask = true}, .support = {.usable = true}
    };
    strcpy(l->folder, path);
    strcpy(l->path, path);
}

void iz_layered_preview(IzLayeredSession *l) {
    ++preview_calls;
    l->preview_ready = true;
}

static bool queue_direct(Browser *b, const char *self, const char *path, uint64_t title,
                         const uint64_t profile[2]) {
    assert(!strcmp(self, app));
    if (profile) {
        assert(!strcmp(path, "sdmc:/Games/test.nup") && title == b->options_game.title_id);
        assert((b->dialog == DIALOG_OPTIONS || b->dialog == DIALOG_GAME_LOG) && profile[0] == 7 && profile[1] == 42);
        ++chosen_calls;
    } else {
        assert(!strcmp(path, "sdmc:/Games/loose") && title == b->layered.id);
        assert(b->dialog == DIALOG_NONE && !b->layered.preview_ready);
        ++direct_calls;
    }
    if (direct_error) b->dialog = DIALOG_LAUNCH_ERROR;
    else b->exit_requested = true;
    return !direct_error;
}

static unsigned layered_starts, saved_layered_starts;
static void layered_request_start(Browser *b, const char *self) {
    assert(!strcmp(self, app));
    assert(b->dialog == DIALOG_LAYERED);
    if (b->layered.direct) {
        assert(iz_layered_switch2_session(&b->layered) && b->layered.preview_ready);
        assert(b->layered.settings.method == IZ_LAYERED_ENABLED);
        ++saved_layered_starts;
        return;
    }
    assert(iz_layered_launch_only(&b->layered) && !b->layered.direct && !b->layered.preview_ready);
    assert(iz_layered_method(&b->layered) == IZ_LAYERED_ENABLED);
    assert(b->layered.settings.method == launch_method && b->layered.settings.ask);
    ++layered_starts;
}

static bool start_switch1(Browser *b, const char *self, const char *path) {
    assert(b->options_game.switch1 && !strcmp(self, app) && !strcmp(path, "sdmc:/Games/test.nsz"));
    ++old_runtime;
    return true;
}

static bool stored_dlc = true, dlc_save_error, dlc_read_error;
static unsigned dlc_writes;
bool iz_read_game_dlc(const char *self, uint64_t id, bool *enabled) {
    assert((id==0x0400000000000002ULL || id==UINT64_C(0x0100000000300000)) && !strcmp(self,app));
    if (dlc_read_error) return false;
    *enabled=stored_dlc;
    return true;
}
bool iz_set_game_dlc(const char *self, uint64_t id, bool enabled) {
    assert((id==0x0400000000000002ULL || id==UINT64_C(0x0100000000300000)) && !strcmp(self,app));
    ++dlc_writes;
    if (dlc_save_error) return false;
    stored_dlc = enabled;
    return true;
}
static bool queue_direct_with_account(Browser *b,const char *self,const char *path,uint64_t id,const uint64_t profile[2],int mode) {
    assert(!mode);
    return queue_direct(b,self,path,id,profile);
}
static void open_diagnostic_log(Browser *b,const char *self,const Entry *game) {
    assert(!strcmp(self,app) && (b->diagnostic==DIAG_LAUNCH_LOG || b->diagnostic==DIAG_RESTORE_LOG) && game==&b->options_game);
    b->dialog=DIALOG_GAME_LOG;
}
static void open_game_settings(Browser *b, const char *self) {
    assert(!strcmp(self, app));
    b->game_setting = GAME_SETTING_LANGUAGE;
    b->dialog = DIALOG_SETTINGS;
}

static void open_ips(Browser *b,const char *self) { assert(self);b->dialog=DIALOG_IPS; }
static void open_switch_content(Browser *b, const Entry *game) {
    assert(game->switch1);
    b->content_return=b->dialog;
    b->dialog = DIALOG_SWITCH_CONTENT;
}

static void notice(Browser *b, const char *reason) { assert(b && *reason); }
static void open_saves(Browser *b) { b->dialog = DIALOG_SWITCH_SAVES; }
static void open_storage(Browser *b) { b->dialog = DIALOG_STORAGE; }
static unsigned nup_intent;
static bool prefer_layered, read_launch_error;
static void open_nup_prepare(Browser *b, unsigned intent) { nup_intent = intent; b->dialog = DIALOG_NUP_PREPARE; }
bool iz_read_game_layered_launch(const char *self, uint64_t id, bool *layered) {
    assert((id==2 || id==0x0400000000000002ULL) && !strcmp(self,app)); *layered=prefer_layered; return !read_launch_error;
}
static void open_nup_play(Browser *b, const char *self) { assert(!strcmp(self, app)); b->dialog = DIALOG_NUP_PLAY; }
static void open_sd_parts(Browser *b) { b->dialog = DIALOG_SD_PARTS; }
static void open_diagnostics(Browser *b, bool from_game) {
    assert(from_game);
    b->dialog = DIALOG_DIAGNOSTICS;
}

static void delete_game_image(Browser *b, Scan *scan) {
    (void)scan;
    ++erase_image;
    b->dialog = DIALOG_NONE;
}

static void delete_all_saves(Browser *b, const char *self) {
    assert(!strcmp(self, app));
    ++erase_saves;
    b->dialog = DIALOG_NONE;
}

typedef struct {
    const char *label;
    int y;
    unsigned color;
} Row;

static Row rows[GAME_OPTION_COUNT];
static size_t row_count;
static unsigned summaries;
static unsigned amber_count, danger_count, selection_count, confirmation_head, confirmation_body;
static int panel_bottom, selection_y;
static const char *page_heading, *game_heading;
static int clip_bottom = HEIGHT;
static unsigned menu_icon_color(IzMenuIcon icon) { (void)icon; return TEAL; }
static unsigned menu_icon_badge(unsigned ink, bool active) { (void)active; return ink; }
static void menu_icon(int x, int y, IzMenuIcon icon, int size, unsigned ink) {
    (void)ink;
    assert(icon >= 0 && icon < MENU_ICON_COUNT && x >= 0 && y >= 0 && x + size <= WIDTH && y + size <= HEIGHT);
}

static void rounded_panel(int x, int y, int width, int height, int radius, unsigned fill, unsigned edge) {
    (void)radius; (void)fill; (void)edge;
    assert(x >= 0 && y >= 0 && width > 0 && height > 0 && x + width <= WIDTH && y + height <= HEIGHT);
    if (!panel_bottom) panel_bottom = y + height;
}

static void rect(int x, int y, int width, int height, unsigned color) {
    (void)width;
    (void)height;
    if (x != 527) return;
    assert(color == TEAL || color == DELETE_TEXT);
    ++selection_count;
    selection_y = y;
}

static int text_width(const char *label, int scale) {
    (void)scale;
    return (int)strlen(label);
}

static void text(int x, int y, const char *label, unsigned ink, unsigned background, int scale, int width) {
    assert(x >= 0 && y >= 0 && x + width <= WIDTH && *label);
    if (panel_bottom) assert(y < panel_bottom);
    if (!strcmp(label,"1.3.0") || !strcmp(label,"DLC  ·  1 of 2 selected")) ++summaries;
    if ((y == 100 || y == 294) && scale == TITLE_TEXT) page_heading = label;
    if (y == 172 && scale == BODY_TEXT) game_heading = label;
    if (x == 600 && scale == BODY_TEXT) {
        assert(row_count < GAME_OPTION_COUNT);
        rows[row_count++] = (Row){label, y, ink};
        danger_count += ink == DELETE_TEXT;
    }
    if (!strcmp(label, "!") || !strcmp(label, "Experimental")) {
        assert(ink == GOLD && (background == HOST_WARNING_BG || background == 0x443928));
        ++amber_count;
    }
    if (ink == GOLD && y == 294) ++confirmation_head;
    if (ink == GOLD && y == 499) ++confirmation_body;
}

static void reset_draw(void) {
    row_count = 0;
    amber_count = danger_count = selection_count = confirmation_head = confirmation_body = 0;
    panel_bottom = selection_y = 0;
    page_heading = game_heading = NULL;
}
'''
code += portion(browser, 'static const char *view_path(', 'static bool library_game(')
code += portion(browser, 'static bool game_is_switch2(', 'static bool host_blocks_game(')
code += portion(browser, 'static bool game_option_available(', '#ifndef IZ_PREVIEW\nstatic void show_game_options_page(')
code += portion(browser, 'static void show_game_options_page(', 'static bool layered_error_can_play_direct(')
code += portion(browser, 'static const char *display_name(', '#ifndef IZ_PREVIEW')
code += portion(browser, 'static bool join_path(', 'static void read_game_text(')
code += '#include "shortcut_browser.inc"\n'
code += portion(browser, 'enum { GAME_MENU_ROW_HEIGHT', 'static void menu_track(')
code += portion(browser, 'static void menu_page_frame(', 'static void game_menu_row(')
code += portion(browser, 'static void draw_experiment_marker(', 'static void draw_game_settings(')
code += portion(browser, 'static const u64 grid_up', '\n#include "grid_navigation.h"')
code += portion(browser, 'typedef struct { Dialog dialog; unsigned page;', 'static bool update_grid_scroll(')
code += portion(layered, 'static Entry layered_game(', 'static bool save_layered_options(')
code += portion((repo / 'src/layered/session.c').read_text(), 'void iz_layered_show(', 'void iz_layered_choose_archive(')
code += 'void iz_home_catalog_close(void) {}\n'
code += portion(layered, 'static void layered_end_clean(IzLayeredSession *l) {', 'static void read_layered_donors(')
code += portion(layered, 'static void open_selected_layered_section(Browser *b, const char *self) {', 'static void open_home_catalog(')
code += portion(layered, 'static void open_layered(Browser *b, const char *self, const char *path,', 'static void open_duplicates(')
code += portion(browser, 'static void launch_with_profile(Browser *b, const char *self) {', 'static bool update_game_options(')
code += portion(browser, 'static bool update_game_options(', 'static bool update_archives(')
code += portion(browser, 'static size_t last_log_page(', 'static void open_diagnostic_log(')
report_start = portion(browser, 'static void open_diagnostic_log(', 'static bool check_switch_image(')
profile_gate = portion(report_start, "    const char *leaf = strrchr(path, '/');", "    b->log_export_name[0]")
code += ('static void report_hint(Browser *b, const Entry *game, const char *path) {\n' + profile_gate + '}\n')
report_footer = portion(browser, '    if (b->dialog == DIALOG_GAME_LOG) {',
                        '\n#ifndef IZ_PREVIEW\n    if (b->dialog == DIALOG_RETURN_SNAPSHOT)')
code += 'static void draw_report_footer(const Browser *b) {\n' + report_footer + '}\n'
report_dispatch = portion(browser, 'static bool update_diagnostics(', '    if (up || down) {')
report_dispatch += portion(browser, '    if (keys == HidNpadButton_Y && b->diagnostic == DIAG_RECOVERY',
                           '    if (keys == HidNpadButton_X && b->diagnostic == DIAG_RECOVERY')
test_open = portion(browser, '        } else if (b->diagnostic == DIAG_TESTS) {',
                    '        } else if (b->diagnostic == DIAG_DETAIL) {').split('\n',1)[1]
code += (report_dispatch + '    if (keys == HidNpadButton_A && b->diagnostic == DIAG_TESTS) {\n'
         '        const Entry *game = &b->options_game;\n' + test_open +
         '        return true;\n    }\n    return false;\n}\n')
code += portion(browser, 'static bool update_launch_error(', 'static bool update_dialog(')
dialog_input = browser[browser.index('static bool update_dialog('):]
options_dispatch = portion(dialog_input, '    if (b->dialog == DIALOG_GLOBAL_SETTINGS ||',
                           '    if (keys & HidNpadButton_B) {\n        b->dialog = DIALOG_NONE;')
code += ('static bool input(Browser *b, u64 keys) {\n    Scan *scan = NULL;\n'
         '    const char *self = app;\n    if (!keys) return false;\n' +
         options_dispatch + '    return false;\n}\n')
confirm_draw = portion(browser, '    int height = 495;',
                       ' else if (b->dialog == DIALOG_SAVE_BACKUP)')
# This harness renders the experimental confirmation. Settings have their own UI test.
confirm_draw = confirm_draw.replace(portion(confirm_draw, '    if (b->dialog == DIALOG_PERFORMANCE)',
                                          '    if (b->dialog == DIALOG_SETTINGS)'), '')
confirm_draw = confirm_draw.replace('    if (b->dialog == DIALOG_SETTINGS) { draw_game_settings(b, current); return; }\n', '')
confirm_draw = confirm_draw.replace('    if (b->dialog == DIALOG_CONFIRM_SETTINGS) { draw_settings_confirmation(b, current); return; }\n', '')
code += 'static void draw_confirmation(const Browser *b, const Entry *current) {\n' + confirm_draw + '\n}\n'
code += r'''
static const Entry switch1 = {
    .name = "Games/test.nsz", .title = "Title", .title_id = 1, .switch1 = true, .archive = true
};
static const Entry nup = {.name = "Games/test.nup", .title = "Title", .title_id = 0x0400000000000002ULL, .nup = true, .nup_addons = NUP_ADDONS_PRESENT};
static const Entry loose = {.name = "Games/loose", .title = "Title", .title_id = 2, .loose = true};
static const Entry archive = {
    .name = "Games/test.xci", .title = "Title", .title_id = 2, .archive = true, .layered_only = true
};
static const Entry prepared = {
    .name = "Games/prepared", .title = "Title", .title_id = 2, .loose = true,
    .layered_only = true, .switch2_edition = true
};

static void check_rows(Browser *b, const char *const *labels, size_t count, size_t selected) {
    reset_draw();
    draw_game_options(b, &b->options_game);
    if(row_count!=count || selection_count!=1)fprintf(stderr,"row count %zu expected %zu, sel %u, %s\n",(size_t)row_count,count,(unsigned)selection_count,b->options_game.name);
    assert(row_count == count && panel_bottom < 982 && selection_count == 1);
    assert(!strcmp(game_heading, display_name(&b->options_game)));
    assert(!strcmp(page_heading, ui_label(b->game_options_tools ? "Advanced" : "Game options")));
    unsigned danger = 0, experimental = 0;
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(rows[i].label, ui_label(labels[i]))) fprintf(stderr, "Row %zu: got %s expected %s\n", i, rows[i].label, ui_label(labels[i]));
        assert(!strcmp(rows[i].label, ui_label(labels[i])));
        if (i) {
            const int gap = rows[i].y - rows[i - 1].y;
            assert(gap == GAME_MENU_ROW_STEP || gap == GAME_MENU_ROW_STEP+46);
        }
        assert(rows[i].y+GAME_MENU_ROW_HEIGHT<=panel_bottom);
        const bool remove = !strncmp(labels[i], "Delete", 6);
        assert((rows[i].color == DELETE_TEXT) == remove);
        if (remove) ++danger;
        if (!strcmp(labels[i], "Compatibility mode")) ++experimental;
    }
    assert(selection_y == rows[selected].y - GAME_MENU_PRIMARY_Y + GAME_MENU_MARK_Y);
    assert(danger_count == danger && amber_count == experimental);
}

static void visit_page(Browser *b, const char *const *labels, size_t count) {
    assert(count && !input(b, HidNpadButton_Up));
    for (size_t i = 0; i < count; ++i) {
        check_rows(b, labels, count, i);
        assert(input(b, HidNpadButton_Down) == (i + 1 < count));
    }
}

static void check_pages(const Entry *game, const char *const *common, size_t common_count,
                        const char *const *tools, size_t tool_count) {
    Browser b = {.iz2s_menu=true};
    open_game_options(&b, game, false);
    assert(b.dialog == DIALOG_OPTIONS && !b.game_options_tools);
    visit_page(&b, common, common_count);
    assert(b.game_option == GAME_OPTION_TOOLS && input(&b, HidNpadButton_A) && b.game_options_tools);
    visit_page(&b, tools, tool_count);
    assert(input(&b, HidNpadButton_B) && !b.game_options_tools && b.game_option == GAME_OPTION_TOOLS);
    assert(input(&b, HidNpadButton_B) && b.dialog == DIALOG_NONE);
}

#define COUNT(items) (sizeof(items) / sizeof((items)[0]))
static void page_matrix(void) {
    const char *const switch1_common[] = {"Launch settings", "Saved data", "Game content", "Game language", "Performance & display", "Show in IZ2S", "Advanced"};
    const char *const switch1_tools[] = {"SD card storage", "Game activity", "Diagnostics", "Split archive", "Source archives", "Compatibility mode",
        "Delete game image", "Delete all saved data"};
    const char *const nup_common[] = {"Launch settings", "Saved data", "Game content", "Game language", "Performance & display", "Show in IZ2S", "Advanced"};
    const char *const direct_tools[] = {"SD card storage", "Game activity", "Diagnostics", "Direct save backups", "Source archives",
        "Delete game image", "Delete all saved data"};
    const char *const nup_tools[] = {"SD card storage", "Game activity", "Diagnostics", "Direct save backups", "Split archive", "Source archives",
        "Launch with a fallback profile", "Delete game image", "Delete all saved data"};
    const char *const archive_tools[] = {"SD card storage", "Game activity", "Diagnostics", "Direct save backups", "Split archive", "Source archives",
        "Delete game image", "Delete all saved data"};
    const char *const layered_common[] = {"Launch settings", "Saved data", "Game content", "Game language", "Performance & display", "Show in IZ2S", "Advanced"};
    check_pages(&switch1, switch1_common, COUNT(switch1_common), switch1_tools, COUNT(switch1_tools));
    check_pages(&nup, nup_common, COUNT(nup_common), nup_tools, COUNT(nup_tools));
    const char *const loose_common[] = {"Launch settings", "Saved data", "Game content", "Game language", "Performance & display", "Show in IZ2S", "Advanced"};
    check_pages(&loose, loose_common, COUNT(loose_common), direct_tools, COUNT(direct_tools));
    check_pages(&archive, layered_common, COUNT(layered_common), archive_tools, COUNT(archive_tools));
    check_pages(&prepared, layered_common, COUNT(layered_common), direct_tools, COUNT(direct_tools));

    Entry incomplete = switch1;
    incomplete.incomplete = true;
    const char *const incomplete_common[] = {"Saved data", "Game language", "Performance & display", "Advanced"};
    const char *const incomplete_tools[] = {"SD card storage", "Game activity", "Diagnostics", "Source archives", "Delete game image", "Delete all saved data"};
    check_pages(&incomplete, incomplete_common, COUNT(incomplete_common), incomplete_tools, COUNT(incomplete_tools));
    incomplete = nup;
    incomplete.incomplete = true;
    const char *const incomplete_nup[] = {"Saved data", "Game language", "Performance & display", "Advanced"};
    check_pages(&incomplete, incomplete_nup, COUNT(incomplete_nup), direct_tools, COUNT(direct_tools));
    incomplete = archive;
    incomplete.incomplete = true;
    incomplete.title_id = 0;
    const char *const unknown_common[] = {"Advanced"};
    const char *const unknown_tools[] = {"Diagnostics", "Delete game image"};
    check_pages(&incomplete, unknown_common, COUNT(unknown_common), unknown_tools, COUNT(unknown_tools));
}
#undef COUNT

static void shortcut_actions(void) {
    char title[8];
    shortcut_text(title, sizeof title, "A🎮B🎮");
    assert(!strcmp(title,"A🎮B"));
    const char malformed[]={'x',(char)0xe0,(char)0x80,'y',0};
    shortcut_text(title,sizeof title,malformed);
    assert(!strcmp(title,"x??y"));
    Entry games[] = {nup, switch1, nup};
    games[0].art_key = 1;
    Browser b = {.items = games, .count = 2, .view = VIEW_LIBRARY};
    IzShortcuts catalog;
    open_game_options(&b, games, false);
    b.game_option = GAME_OPTION_IZ2S;
    assert(!game_option_visible(&b, GAME_OPTION_IZ2S) && !input(&b, HidNpadButton_A));
    assert(!shortcut_options(&b, HidNpadButton_X));
    b.iz2s_menu = true;
    for (unsigned i = 0; i < 2; ++i) {
        open_game_options(&b, games + i, false);
        b.game_option = GAME_OPTION_CONTENT;
        assert(input(&b,HidNpadButton_A) && content_row(b.game_option));
        b.game_option=GAME_OPTION_MODS;
        if (game_option_visible(&b,GAME_OPTION_IPS)) {
            assert(input(&b,HidNpadButton_Down) && b.game_option==GAME_OPTION_IPS);
            assert(input(&b,HidNpadButton_A) && b.dialog==DIALOG_IPS);
            b.dialog=DIALOG_OPTIONS;
        }
        assert(input(&b,HidNpadButton_B) && b.game_option==GAME_OPTION_CONTENT);
        assert(input(&b, HidNpadButton_Down) && b.game_option == GAME_OPTION_LANGUAGE);
        assert(input(&b, HidNpadButton_Down) && b.game_option == GAME_OPTION_SETTINGS);
        assert(input(&b, HidNpadButton_Down) && b.game_option == GAME_OPTION_IZ2S && !b.shortcut_published);
        assert(!input(&b, HidNpadButton_R));
        b.library_scan_complete = false;
        assert(input(&b, HidNpadButton_A) && !global_inputs);
        assert(strstr(b.shortcut_status, "Refresh") &&
               iz_shortcuts_read(&catalog) == (i ? IZ_SHORTCUT_READY : IZ_SHORTCUT_MISSING));
        b.library_scan_complete = true;
        assert(input(&b, HidNpadButton_A) && iz_shortcuts_read(&catalog) == IZ_SHORTCUT_READY);
        assert(b.dialog == DIALOG_OPTIONS && b.shortcut_published);
        assert(catalog.count == i + 1 && !catalog.entries[i].confirmed[0]);
        assert(!!catalog.entries[i].icon[0] == !i);
        assert(input(&b, HidNpadButton_X) && iz_shortcuts_read(&catalog) == IZ_SHORTCUT_READY);
        assert(catalog.count == i + 1 && !strcmp(catalog.entries[i].confirmed, IZ_NUP_VERSION));
        assert(!input(&b, HidNpadButton_Y | HidNpadButton_A));
        assert(input(&b, HidNpadButton_A) && iz_shortcuts_read(&catalog) == IZ_SHORTCUT_READY);
        assert(!strcmp(catalog.entries[i].confirmed, IZ_NUP_VERSION));
        assert(input(&b, HidNpadButton_B) && b.dialog == DIALOG_NONE);
    }
    b.count = 3;
    refresh_shortcuts(&b);
    assert(iz_shortcuts_read(&catalog) == IZ_SHORTCUT_READY && !catalog.entries[0].available);
    b.count = 2;
    refresh_shortcuts(&b);
    assert(iz_shortcuts_read(&catalog) == IZ_SHORTCUT_READY && catalog.entries[0].available);
    open_game_options(&b, games + 1, false);
    b.game_option = GAME_OPTION_TOOLS;
    assert(input(&b, HidNpadButton_Up) && b.game_option == GAME_OPTION_IZ2S && b.shortcut_published);
    assert(input(&b, HidNpadButton_Y) && iz_shortcuts_read(&catalog) == IZ_SHORTCUT_READY);
    assert(catalog.count == 1 && catalog.entries[0].icon[0] && !global_inputs);
    assert(b.detail_list && b.detail_list->count==1 && b.details_due==1);
    // Explicit pins and exclusions must beat both global states.
    b.original_global_settings.iz2s_all = true;
    refresh_shortcuts(&b);
    assert(b.detail_list->count == 1 && b.shortcut_rule == IZ_PIN_NEVER);
    assert(input(&b, HidNpadButton_R) && b.shortcut_rule == IZ_PIN_DEFAULT);
    assert(b.detail_list->count == 2 && !b.detail_list->entries[1].confirmed[0]);
    uint64_t generation = b.detail_list->generation;
    refresh_shortcuts(&b);
    assert(b.detail_list->generation == generation);
    b.library_scan_complete = false;
    b.original_global_settings.iz2s_all = false;
    refresh_shortcuts(&b);
    assert(iz_shortcuts_read(&catalog)==IZ_SHORTCUT_READY && catalog.generation == generation);
    b.library_scan_complete = true;
    refresh_shortcuts(&b);
    assert(b.detail_list->count == 1 && b.detail_list->entries[0].confirmed[0]);
    open_game_options(&b, games, false);
    b.game_option = GAME_OPTION_IZ2S;
    read_shortcut_status(&b);
    assert(b.shortcut_rule == IZ_PIN_ALWAYS && input(&b, HidNpadButton_R));
    assert(!b.detail_list->count);
    assert(input(&b,HidNpadButton_Y) && b.shortcut_rule == IZ_PIN_NEVER);
    b.original_global_settings.iz2s_all = true;
    refresh_shortcuts(&b);
    assert(b.detail_list->count==1 && !b.detail_list->entries[0].confirmed[0]);
    assert(input(&b,HidNpadButton_R) && b.detail_list->count==2);
    // New games are included on the next full scan. Missing automatic
    // entries and ambiguous duplicate IDs never become pinned by accident.
    b.count=3;
    refresh_shortcuts(&b);
    assert(b.detail_list->count==1);
    games[2].title_id++;
    games[2].incomplete=true;
    refresh_shortcuts(&b);
    assert(b.detail_list->count==2);
    games[2].incomplete=false;
    refresh_shortcuts(&b);
    assert(b.detail_list->count==3);
    Entry *large=calloc(65,sizeof *large);
    assert(large);
    for (unsigned i=0; i<65; ++i) {
        large[i]=nup;
        large[i].title_id=0x0400000000001000ull+4096*i;
    }
    b.items=large;
    b.count=65;
    b.shortcut_notify=true;
    refresh_shortcuts(&b);
    assert(b.detail_list->count==64 && b.details_due==UINT64_MAX && strstr(b.shortcut_feedback,"64"));
    IzShortcut late;
    describe_shortcut(large+64,&late);
    assert(!iz_shortcut_find(b.detail_list,late.id));
    open_game_options(&b, large+64, false);
    b.game_option=GAME_OPTION_IZ2S;
    read_shortcut_status(&b);
    assert(input(&b,HidNpadButton_A) && b.detail_list->count==64);
    assert(!strcmp(b.detail_list->entries[0].id,late.id));
    b.original_global_settings.iz2s_all=false;
    refresh_shortcuts(&b);
    assert(b.detail_list->count==1 && !strcmp(b.detail_list->entries[0].id,late.id));
    assert(input(&b,HidNpadButton_R) && !b.detail_list->count);
    free(large);
    b.items=games;
    b.count=2;
    set_detail_list(&b,NULL); assert(!b.details_due && !b.detail_list);
    for (Dialog d = DIALOG_GLOBAL_SETTINGS; d <= DIALOG_CONFIRM_GLOBAL; ++d) {
        b.dialog = d;
        assert(input(&b, HidNpadButton_A));
    }
    assert(global_inputs == 3);
}

static void actions(void) {
    Browser b = {.iz2s_menu=true};
    open_game_options(&b, &nup, false);
    b.game_option = GAME_OPTION_SAVES;
    assert(input(&b, HidNpadButton_A) && b.dialog == DIALOG_SWITCH_SAVES);
    open_game_options(&b, &nup, false);
    b.game_option = GAME_OPTION_SAVES;
    prefer_layered = true;
    const unsigned before_saves = open_calls;
    assert(input(&b, HidNpadButton_A) && b.dialog == DIALOG_LAYERED_WAIT && open_calls == before_saves + 1);
    assert(b.layered_work.settings_only && b.layered_work.settings_section == GAME_OPTION_SAVES && !b.layered_work.path[0]);
    assert(b.layered_work.entry.title_id == nup.title_id && b.options_game.nup);
    prefer_layered = false;
    open_game_options(&b, &nup, false);
    b.game_option = GAME_OPTION_LAUNCH;
    assert(input(&b, HidNpadButton_A) && b.dialog == DIALOG_NUP_PLAY);
    open_game_options(&b, &nup, false);
    b.game_option = GAME_OPTION_MODS;
    assert(input(&b, HidNpadButton_Up) && b.game_option == GAME_OPTION_UPDATES);
    assert(b.dlc_loaded && b.dlc_enabled && !dlc_writes);
    reset_draw(); draw_game_options(&b,&b.options_game);
    assert(row_count==3 && !strcmp(rows[0].label,"DLC") && !strcmp(rows[1].label,"RomFS mods"));
    assert(input(&b,HidNpadButton_Down) && !dlc_writes);
    dlc_read_error = true;
    assert(input(&b,HidNpadButton_Up) && b.nup_dlc_unreadable && b.dialog == DIALOG_OPTIONS);
    assert(input(&b,HidNpadButton_A) && b.nup_dlc_unreadable && !dlc_writes);
    dlc_read_error = false;
    assert(input(&b,HidNpadButton_A) && b.dlc_loaded && !b.nup_dlc_unreadable && b.dlc_enabled && !dlc_writes);
    dlc_save_error = true;
    assert(input(&b,HidNpadButton_A) && b.dlc_write_failed && b.dlc_enabled && stored_dlc && dlc_writes == 1);
    dlc_save_error = false;
    assert(input(&b,HidNpadButton_A) && !b.dlc_write_failed && !b.dlc_enabled && !stored_dlc && dlc_writes == 2);
    assert(b.dialog == DIALOG_OPTIONS && b.game_option == GAME_OPTION_UPDATES);
    assert(input(&b,HidNpadButton_Down) && input(&b,HidNpadButton_Up) && !b.dlc_enabled && dlc_writes == 2);
    assert(input(&b,HidNpadButton_A) && b.dlc_enabled && stored_dlc && dlc_writes == 3);
    Entry folder = loose;
    folder.title_id=UINT64_C(0x0400000000300000);
    assert(!game_option_available(&folder,GAME_OPTION_UPDATES));
    folder.nup_addons=NUP_ADDONS_PRESENT;
    assert(game_option_available(&folder,GAME_OPTION_UPDATES));
    folder.incomplete=true;
    assert(!game_option_available(&folder,GAME_OPTION_UPDATES));
    Entry plain = nup;
    for (unsigned status = NUP_ADDONS_UNKNOWN; status <= NUP_ADDONS_NONE; ++status) {
        plain.nup_addons = status;
        open_game_options(&b,&plain,false);
        b.game_option = GAME_OPTION_UPDATES;
        assert(!input(&b,HidNpadButton_A) && b.dialog == DIALOG_OPTIONS);
        b.items=&plain; b.count=1; b.selected=0;
        assert(open_game_content(&b,app) && b.game_option == GAME_OPTION_MODS && b.dialog==DIALOG_OPTIONS);
        assert(input(&b,HidNpadButton_A));
        assert(b.dialog == DIALOG_LAYERED && b.layered.screen == IZ_LFS_MODSETS && b.layered.mods_loaded && !*b.layered.folder);
        layered_back(&b);
        assert(b.dialog==DIALOG_OPTIONS && input(&b,HidNpadButton_B) && b.dialog==DIALOG_NONE && !b.selected);
    }
    plain = nup;
    open_game_options(&b,&plain,false);
    b.game_option=GAME_OPTION_MODS;
    assert(input(&b, HidNpadButton_Up) && b.game_option == GAME_OPTION_UPDATES);
    assert(b.dialog == DIALOG_OPTIONS && b.dlc_loaded && b.dlc_enabled && dlc_writes == 3);
    assert(input(&b,HidNpadButton_B) && b.game_option==GAME_OPTION_CONTENT && b.dialog==DIALOG_OPTIONS);
    open_game_options(&b, &nup, false);
    b.game_option = GAME_OPTION_MODS;
    assert(input(&b, HidNpadButton_A) && b.dialog == DIALOG_LAYERED && b.layered.screen == IZ_LFS_MODSETS && b.layered.mods_loaded && !*b.layered.folder);
    open_game_options(&b, &switch1, false);
    b.game_option = GAME_OPTION_UPDATES;
    assert(input(&b, HidNpadButton_A) && b.dialog == DIALOG_SWITCH_CONTENT && b.content_return==DIALOG_OPTIONS);
    assert(!game_setting_visible(&b.options_game, GAME_SETTING_REPORTED));

    for (unsigned split = 0; split < 2; ++split) {
        Entry base = switch1;
        base.title_id=0; base.needs_exefs=true;
        strcpy(base.name, split ? "Games/Title.nsz.001" : "Games/Title.nsz");
        b.items=&base; b.count=1; b.selected=0;
        assert(open_game_content(&b,app) && b.game_option==GAME_OPTION_UPDATES);
        assert(!game_option_visible(&b, GAME_OPTION_SAVES) && !game_option_visible(&b, GAME_OPTION_MODS));
        assert(b.dialog==DIALOG_OPTIONS && input(&b,HidNpadButton_A) && b.dialog==DIALOG_SWITCH_CONTENT && b.content_return==DIALOG_OPTIONS);
        base.incomplete=true;
        assert(!open_game_content(&b,app));
        base.incomplete=false;
        strcpy(base.name,"Games/Title.nsz.update.nsp");
        assert(!open_game_content(&b,app));
    }
    b.items=&plain;
    const Entry *native[] = {&loose, &archive, &prepared};
    for (size_t i = 0; i < sizeof(native) / sizeof(native[0]); ++i) {
        open_game_options(&b, native[i], false);
        b.game_option = GAME_OPTION_UPDATES;
        assert(!input(&b, HidNpadButton_A) && b.dialog == DIALOG_OPTIONS);
    }
    Entry raw_archive = archive;
    raw_archive.layered_only = false;
    open_game_options(&b, &raw_archive, false);
    b.game_option = GAME_OPTION_DELETE_IMAGE;
    assert(!input(&b, HidNpadButton_A) && !erase_image && b.dialog == DIALOG_OPTIONS);
    b.game_option = GAME_OPTION_TOOLS;
    assert(input(&b, HidNpadButton_A) && b.game_option == GAME_OPTION_STORAGE);
    assert(input(&b, HidNpadButton_Down) && b.game_option == GAME_OPTION_ACTIVITY);
    assert(input(&b, HidNpadButton_Down) && b.game_option == GAME_OPTION_DIAGNOSTICS);
    assert(input(&b, HidNpadButton_Down) && b.game_option == GAME_OPTION_BACKUP);
    Browser backup=b;
    assert(input(&backup,HidNpadButton_X) && backup.direct_backups.include_layered);
    backup=b; backup.recovery_retry=true;
    assert(input(&backup,HidNpadButton_X) && !backup.direct_backups.include_layered);
    assert(input(&b, HidNpadButton_Down) && b.game_option == GAME_OPTION_ARCHIVE);
    assert(input(&b, HidNpadButton_A) && b.dialog == DIALOG_SD_PARTS);
    open_game_options(&b, &raw_archive, false);
    b.game_option = GAME_OPTION_TOOLS;
    assert(input(&b, HidNpadButton_A));
    assert(input(&b, HidNpadButton_Down) && b.game_option == GAME_OPTION_ACTIVITY);
    assert(input(&b, HidNpadButton_Down) && b.game_option == GAME_OPTION_DIAGNOSTICS);
    assert(input(&b, HidNpadButton_A) && b.dialog == DIALOG_DIAGNOSTICS);
    open_game_options(&b, &archive, false);
    b.game_option = GAME_OPTION_MODS;
    assert(input(&b, HidNpadButton_A) && b.dialog == DIALOG_LAYERED && b.layered.screen == IZ_LFS_MODSETS);
    assert(b.layered.settings_only && !b.layered.history_count);
    iz_layered_show(&b.layered, IZ_LFS_MODS_MENU);
    layered_back(&b);
    assert(b.dialog == DIALOG_LAYERED && b.layered.screen == IZ_LFS_MODSETS);
    layered_back(&b);
    assert(b.dialog == DIALOG_OPTIONS && b.game_option == GAME_OPTION_MODS);
    // L3 always opens Game content. B unwinds the editor and then the page.
    Entry content_games[] = {switch1, archive};
    b.items = content_games; b.count = 2; b.selected = 1;
    assert(open_game_content(&b,app) && !b.archive_return);
    assert(!strcmp(b.options_game.name, archive.name));
    assert(b.dialog==DIALOG_OPTIONS && b.game_option==GAME_OPTION_MODS);
    reset_draw(); draw_game_options(&b,&b.options_game);
    assert(!strcmp(page_heading,"Game content") && row_count==3);
    assert(!strcmp(rows[0].label,"DLC") && !game_option_visible(&b,GAME_OPTION_UPDATES));
    assert(!strcmp(rows[1].label,"RomFS mods") && !strcmp(rows[2].label,"IPS patches"));
    assert(input(&b,HidNpadButton_A));
    assert(b.dialog==DIALOG_LAYERED && b.layered.screen==IZ_LFS_MODSETS);
    layered_back(&b);
    assert(b.dialog==DIALOG_OPTIONS && input(&b,HidNpadButton_B) && b.dialog==DIALOG_NONE && b.selected==1);
    b.selected = 0;
    assert(open_game_content(&b,app) && !strcmp(b.options_game.name, switch1.name));
    assert(b.dialog==DIALOG_OPTIONS && b.game_option==GAME_OPTION_UPDATES);
    strcpy(b.content_tags.version,"1.3.0");
    strcpy(b.content_tags.dlc,"DLC  ·  1 of 2 selected");
    summaries=0;
    reset_draw(); draw_game_options(&b,&b.options_game);
    assert(summaries==2 && row_count==3 && !strcmp(rows[0].label,"Updates & DLC"));
    memset(&b.content_tags,0,sizeof b.content_tags);
    assert(!strcmp(rows[1].label,"RomFS mods") && !strcmp(rows[2].label,"IPS patches"));
    assert(input(&b,HidNpadButton_Down) && b.game_option==GAME_OPTION_MODS);
    assert(input(&b,HidNpadButton_Up) && b.game_option==GAME_OPTION_UPDATES);
    assert(!b.dlc_loaded && dlc_writes==3);
    assert(input(&b,HidNpadButton_A) && b.dialog==DIALOG_SWITCH_CONTENT && b.content_return==DIALOG_OPTIONS && !b.selected);
    b.selected = b.count; assert(!open_game_content(&b,app));
    b.count = b.selected = 0; assert(!open_game_content(&b,app));
    open_game_options(&b, &switch1, false);
    const unsigned before_launch = open_calls;
    b.game_option = GAME_OPTION_LAUNCH;
    assert(input(&b, HidNpadButton_A) && b.dialog == DIALOG_LAYERED_WAIT && b.layered_work.settings_only);
    assert(!strcmp(b.layered_work.path, "sdmc:/Games/test.nsz") && open_calls == before_launch + 1);
}

static void layered_return(void) {
    Browser b = {.dialog = DIALOG_LAYERED, .layered_entry = switch1};
    b.layered.screen = IZ_LFS_CHOOSE_DONOR;
    b.layered.cursor = 3;
    b.layered.nsz = true;
    b.layered.settings.slot = 4;
    b.layered.history[0] = (IzLayeredPage){IZ_LFS_SETTINGS, 7};
    b.layered.history_count = 1;
    b.layered.id = 0x010013c00e930000;
    strcpy(b.layered.name, "Layered game");
    open_layered_game_options(&b);
    assert(b.dialog == DIALOG_OPTIONS && b.options_from_layered && b.options_game.title_id == b.layered.id);
    assert(!strcmp(display_name(&b.options_game), "Layered game"));
    b.game_option = GAME_OPTION_LAUNCH;
    assert(input(&b, HidNpadButton_A) && b.dialog == DIALOG_LAYERED && b.layered_options.active);
    assert(b.layered.settings_only && b.layered.cursor == IZ_LAYERED_DONOR_ROW);
    b.layered.settings.slot = 5;
    close_layered_options_editor(&b);
    assert(b.dialog == DIALOG_OPTIONS && b.game_option == GAME_OPTION_LAUNCH);
    assert(b.layered.screen == IZ_LFS_CHOOSE_DONOR && b.layered.cursor == 3 && !b.layered.settings_only);
    assert(b.layered.settings.slot == 4 && b.layered.history_count == 1 && b.layered.history[0].cursor == 7);
    b.game_option = GAME_OPTION_TOOLS;
    assert(input(&b, HidNpadButton_A) && b.game_options_tools && b.options_from_layered);
    assert(input(&b, HidNpadButton_B) && !b.game_options_tools && b.options_from_layered);
    assert(input(&b, HidNpadButton_B) && b.dialog == DIALOG_LAYERED && !b.options_from_layered && donor_refreshes == 1);
    assert(b.layered.screen == IZ_LFS_CHOOSE_DONOR && b.layered.cursor == 3);
}

typedef struct { NavigationRepeat repeat; NavigationPage previous; u64 now; } Pad;
static const HidAnalogStickState neutral = {0}, down = {0, -22000};

static bool frame(Browser *b, Pad *pad, u64 held, u64 pressed, HidAnalogStickState stick) {
    const u64 keys = page_buttons(&pad->repeat, &pad->previous, navigation_page(b), true,
                                  held, pressed, neutral, stick, pad->now);
    pad->now += GRID_REPEAT_INTERVAL_NS;
    return input(b, keys);
}

static void held_and_confirmation(void) {
    Browser b = {0};
    Pad pad = {0};
    open_game_options(&b, &switch1, false);
    for (unsigned i = 0; i < 20; ++i) frame(&b, &pad, HidNpadButton_Down, 0, neutral);
    assert(b.game_option == GAME_OPTION_TOOLS && !b.game_options_tools);
    assert(frame(&b, &pad, HidNpadButton_A | HidNpadButton_Down, HidNpadButton_A, down));
    assert(b.game_options_tools && b.game_option == GAME_OPTION_STORAGE);
    for (unsigned i = 0; i < 5; ++i) assert(!frame(&b, &pad, HidNpadButton_A, 0, down));
    for (unsigned i = 0; i < 5; ++i) assert(!frame(&b, &pad, 0, 0, down));
    assert(!frame(&b, &pad, 0, 0, neutral));
    for (unsigned i = 0; i < 20; ++i) frame(&b, &pad, 0, 0, down);
    assert(b.game_option == GAME_OPTION_DELETE_ALL_SAVES && !erase_saves);
    assert(!frame(&b, &pad, 0, 0, neutral));
    assert(frame(&b, &pad, HidNpadButton_A, HidNpadButton_A, neutral));
    assert(b.dialog == DIALOG_DELETE_ALL_SAVES && !erase_saves);
    for (unsigned i = 0; i < 5; ++i) assert(!frame(&b, &pad, HidNpadButton_A, 0, neutral));
    assert(!erase_saves && !erase_image);
    assert(input(&b, HidNpadButton_B | HidNpadButton_A) && b.dialog == DIALOG_OPTIONS && b.game_options_tools);
    assert(b.game_option == GAME_OPTION_DELETE_ALL_SAVES && !erase_saves && !erase_image);
    assert(input(&b, HidNpadButton_Up) && b.game_option == GAME_OPTION_DELETE_IMAGE);
    assert(input(&b, HidNpadButton_A) && b.dialog == DIALOG_DELETE_IMAGE && !erase_image);
    assert(input(&b, HidNpadButton_B) && b.dialog == DIALOG_OPTIONS && !erase_image);
    assert(input(&b, HidNpadButton_A) && input(&b, HidNpadButton_A) && erase_image == 1 && !erase_saves);

    open_game_options(&b, &switch1, false);
    b.game_option = GAME_OPTION_TOOLS;
    assert(input(&b, HidNpadButton_A));
    b.game_option = GAME_OPTION_DELETE_ALL_SAVES;
    assert(input(&b, HidNpadButton_A) && b.dialog == DIALOG_DELETE_ALL_SAVES && !erase_saves);
    assert(input(&b, HidNpadButton_A) && erase_image == 1 && erase_saves == 1);

    open_game_options(&b, &switch1, false);
    b.game_option = GAME_OPTION_TOOLS;
    assert(input(&b, HidNpadButton_A));
    b.game_option = GAME_OPTION_COMPATIBILITY;
    assert(frame(&b, &pad, HidNpadButton_A, HidNpadButton_A, neutral));
    for (unsigned i = 0; i < 5; ++i) assert(!frame(&b, &pad, HidNpadButton_A, 0, neutral));
    assert(b.dialog == DIALOG_CONFIRM_COMPATIBILITY && !old_runtime);
    reset_draw();
    draw_confirmation(&b, &b.options_game);
    assert(confirmation_head == 1 && confirmation_body == 1 && amber_count == 1);
    assert(!strcmp(page_heading, "Experimental launch?"));
    assert(input(&b, HidNpadButton_B | HidNpadButton_A) && b.game_options_tools && !old_runtime);
    assert(b.dialog == DIALOG_OPTIONS && b.game_option == GAME_OPTION_COMPATIBILITY);
    assert(input(&b, HidNpadButton_A) && !old_runtime);
    assert(input(&b, HidNpadButton_A) && b.exit_requested && old_runtime == 1);
}

static void unicode_title(void) {
    Browser b = {.iz2s_menu=true};
    Entry game = switch1;
    strcpy(game.title, "A long game title with UTF-8 characters — Café adventure edition");
    open_game_options(&b, &game, false);
    reset_draw();
    draw_game_options(&b, &b.options_game);
    assert(!strcmp(page_heading, "Game options") && !strcmp(game_heading, game.title));
    assert(!strcmp(rows[0].label, "Launch settings"));
    assert(!strcmp(rows[3].label,"Game language") && !strcmp(rows[4].label,"Performance & display"));
    assert(!strcmp(rows[2].label, "Game content"));
    assert(!strcmp(rows[5].label, "Show in IZ2S") && !strcmp(rows[6].label, "Advanced"));
    b.game_option = GAME_OPTION_TOOLS;
    assert(input(&b, HidNpadButton_A));
    reset_draw();
    draw_game_options(&b, &b.options_game);
    assert(!strcmp(page_heading, "Advanced") && amber_count == 1 && danger_count == 2);
    assert(!strcmp(rows[3].label, "Split archive"));
    assert(!strcmp(rows[7].label, "Delete all saved data"));
    b.game_option = GAME_OPTION_COMPATIBILITY;
    assert(input(&b, HidNpadButton_A));
    reset_draw();
    draw_confirmation(&b, &b.options_game);
    assert(!strcmp(page_heading, "Experimental launch?"));
    assert(input(&b, HidNpadButton_B) && old_runtime == 1);
}

static void check_profile_selection(void) {
    for (unsigned mode = 1; mode <= 3; ++mode) {
        Browser b = {0};
        open_game_options(&b, &nup, false);
        show_game_options_page(&b, true, GAME_OPTION_DIRECT_PROFILE);
        picker_mode = mode;
        assert(input(&b, HidNpadButton_A) && b.dialog == DIALOG_OPTIONS);
        assert(!b.exit_requested && !chosen_calls && b.profile_status);
        assert(b.profile_picker_returned == (mode != 3));
    }
    Browser b = {0};
    open_game_options(&b, &nup, false);
    show_game_options_page(&b, true, GAME_OPTION_DIRECT_PROFILE);
    picker_mode = 0;
    direct_error = true;
    assert(input(&b, HidNpadButton_A) && b.dialog == DIALOG_LAUNCH_ERROR);
    assert(!b.exit_requested && chosen_calls == 1 && b.profile_launch_return == DIALOG_OPTIONS && !b.profile_status);
    direct_error = false;
    b.dialog = DIALOG_OPTIONS;
    assert(input(&b, HidNpadButton_A) && b.exit_requested && chosen_calls == 2);

    b = (Browser){.host_blocked = true};
    open_game_options(&b, &nup, false);
    show_game_options_page(&b, true, GAME_OPTION_DIRECT_PROFILE);
    assert(input(&b, HidNpadButton_A) && b.dialog == DIALOG_HOST_REQUIRED);
    assert(!b.exit_requested && host_warning == 1 && picker_calls == 4 && chosen_calls == 2);
}

static void check_crash_profile_retry(void) {
    const char *current = "sdmc:/nup-0400486024dec000/crash.txt";
    Browser b = {.diagnostic = DIAG_CRASH, .dialog = DIALOG_GAME_LOG, .options_game = nup,
        .log = {.text = "recognized report", .lines = 64, .longest_line = 100}, .log_first = 20, .log_column = 48};
    strcpy(b.log_path, current);
    report_hint(&b, &b.options_game, current);
    assert(b.log_profile_retry && hint_checks == 1);
    draw_report_footer(&b);
    assert(report_shortcut_count == 3 && !strcmp(report_shortcuts[2], "Retry with profile"));
    report_hint(&b, &b.options_game, "sdmc:/nup-0400486024dec000/crash.prev.txt");
    assert(!b.log_profile_retry && hint_checks == 1);
    report_shortcut_count = 0;
    draw_report_footer(&b);
    assert(report_shortcut_count == 2);
    report_hint(&b, &b.options_game, "sdmc:/nup-0400486024dec000/.crash-report.retired");
    assert(!b.log_profile_retry && hint_checks == 1);
    b.diagnostic = DIAG_PREVIOUS_CRASH;
    report_hint(&b, &b.options_game, current);
    assert(!b.log_profile_retry && hint_checks == 1);
    b.diagnostic = DIAG_GAME_LOG;
    report_hint(&b, &b.options_game, current);
    assert(!b.log_profile_retry && hint_checks == 1);
    b.diagnostic = DIAG_CRASH;
    b.layered_recovery_tools = true;
    report_hint(&b, &b.options_game, current);
    assert(!b.log_profile_retry && hint_checks == 1);
    b.layered_recovery_tools = false;
    Entry absent = nup, incomplete = nup, blank = {0};
    absent.name[0] = '\0';
    incomplete.incomplete = true;
    Entry ineligible[] = {switch1, prepared, absent, incomplete, blank};
    for (size_t i = 0; i < sizeof ineligible / sizeof *ineligible; ++i) {
        report_hint(&b, &ineligible[i], current);
        assert(!b.log_profile_retry && hint_checks == 1);
    }
    b.log.text = "unrelated report";
    report_hint(&b, &b.options_game, current);
    assert(!b.log_profile_retry && hint_checks == 2);
    const unsigned before_picker = picker_calls, before_launch = chosen_calls;
    assert(update_diagnostics(&b, app, HidNpadButton_Y) && picker_calls == before_picker);

    b.log.text = "recognized report";
    report_hint(&b, &b.options_game, current);
    assert(b.log_profile_retry && hint_checks == 3);
    assert(update_diagnostics(&b, app, HidNpadButton_X | HidNpadButton_Y));
    assert(report_exports == 1 && picker_calls == before_picker && !strcmp(b.log_export_name, "crash.txt"));
    picker_mode = 1;
    assert(update_diagnostics(&b, app, HidNpadButton_Y));
    assert(b.dialog == DIALOG_GAME_LOG && b.log_profile_retry && b.profile_picker_returned);
    assert(b.diagnostic_status && !b.profile_status && !b.log_export_name[0]);
    assert(b.log_first == 20 && b.log_column == 48 && picker_calls == before_picker + 1);
    assert(chosen_calls == before_launch && !b.exit_requested);

    b.host_blocked = true;
    assert(update_diagnostics(&b, app, HidNpadButton_Y));
    assert(b.dialog == DIALOG_HOST_REQUIRED && b.host_dialog_return == DIALOG_GAME_LOG);
    assert(picker_calls == before_picker + 1 && chosen_calls == before_launch);
    b.dialog = b.host_dialog_return;
    b.host_blocked = false;
    picker_mode = 0;
    direct_error = true;
    assert(update_diagnostics(&b, app, HidNpadButton_Y) && b.dialog == DIALOG_LAUNCH_ERROR);
    assert(b.profile_launch_return == DIALOG_GAME_LOG && !b.exit_requested);
    assert(update_launch_error(&b, app, HidNpadButton_B) && b.dialog == DIALOG_GAME_LOG);
    assert(b.log_profile_retry && b.log_first == 20 && b.log_column == 48);
    assert(b.profile_launch_return == DIALOG_NONE);
    direct_error = false;
    assert(update_diagnostics(&b, app, HidNpadButton_Y) && b.exit_requested);
    assert(picker_calls == before_picker + 3 && chosen_calls == before_launch + 2);

    b.log.text = malloc(1);
    assert(b.log.text);
    assert(update_diagnostics(&b, app, HidNpadButton_B | HidNpadButton_Y));
    assert(b.dialog == DIALOG_DIAGNOSTICS && !b.log_profile_retry && !b.log.text);
    assert(picker_calls == before_picker + 3);

    b.dialog = DIALOG_GAME_LOG;
    b.diagnostic = DIAG_LAST_GAME;
    b.return_snapshot.game = b.options_game.title_id;
    report_shortcut_count = 0;
    draw_report_footer(&b);
    assert(report_shortcut_count == 3 && !strcmp(report_shortcuts[2], "Back up this session"));
    assert(update_diagnostics(&b, app, HidNpadButton_Y));
    assert(b.dialog == DIALOG_RETURN_SNAPSHOT && snapshots == 1);
    assert(!strcmp(ui_label("Retry with profile"), "Retry with profile"));
    assert(!strcmp(ui_label("This report shows a launch profile error."), "This report shows a launch profile error."));
}

static void launch_error_tools(void) {
    Browser r={.dialog=DIALOG_DIAGNOSTICS,.diagnostic=DIAG_RECOVERY};
    assert(!update_diagnostics(&r, app, HidNpadButton_Y));
    r.recovery_retry=true;
    assert(update_diagnostics(&r, app, HidNpadButton_Y));
    assert(r.dialog==DIALOG_GAME_LOG && r.diagnostic==DIAG_RESTORE_LOG && r.recovery_log_shortcut);
    assert(update_diagnostics(&r, app, HidNpadButton_B));
    assert(r.dialog==DIALOG_DIAGNOSTICS && r.diagnostic==DIAG_RECOVERY && !r.recovery_log_shortcut && r.recovery_retry);
    Browser b = {.dialog = DIALOG_LAUNCH_ERROR, .profile_launch_return = DIALOG_NUP_PLAY};
    assert(update_launch_error(&b, app, HidNpadButton_X) && b.dialog == DIALOG_GAME_LOG && b.direct_error_log);
    assert(update_diagnostics(&b, app, HidNpadButton_B) && b.dialog == DIALOG_LAUNCH_ERROR && !b.direct_error_log);
    assert(update_launch_error(&b, app, HidNpadButton_B | HidNpadButton_X) && b.dialog == DIALOG_NUP_PLAY);
    char previous_log[] = "Previous crash log";
    b.log.text = previous_log;
    b.dialog = DIALOG_LAUNCH_ERROR;
    b.profile_launch_return = DIALOG_GAME_LOG;
    assert(update_launch_error(&b, app, HidNpadButton_X) && b.dialog == DIALOG_GAME_LOG && b.log.text == previous_log);

    b.options_game = nup;
    b.dialog = DIALOG_LAUNCH_ERROR;
    b.profile_launch_return = DIALOG_OPTIONS;
    b.launch_error.title = nup.title_id;
    strcpy(b.launch_error.path,"sdmc:/Games/test.nup");
    b.direct_launch_retry = b.direct_retry_has_profile = true;
    b.direct_retry_profile[0] = 7; b.direct_retry_profile[1] = 42;
    const unsigned before = chosen_calls;
    assert(update_launch_error(&b, app, HidNpadButton_A) && b.exit_requested && chosen_calls == before + 1);
    chosen_calls = before;
}

static void check_compatibility_keys(void) {
    Browser b = {.diagnostic=DIAG_TESTS,.dialog=DIALOG_GAME_LOG,.options_game=nup,.host_program_id=0xaa};
    assert(diagnostic_available(&b.options_game,DIAG_TESTS));
    report_shortcut_count=0;
    draw_report_footer(&b);
    assert(report_shortcut_count==5 && !strcmp(report_shortcuts[4],"Record"));
    assert(update_diagnostics(&b,app,HidNpadButton_A) && !store_calls && b.diagnostic_status);
    for (unsigned i=0;i<6;i++) assert(update_diagnostics(&b,app,HidNpadButton_R));
    assert(!strcmp(br_test_labels[b.test_stage],"Reloaded save"));
    assert(update_diagnostics(&b,app,HidNpadButton_Y) && b.test_layered && !b.test_stage);
    assert(update_diagnostics(&b,app,HidNpadButton_A) && !store_calls && b.diagnostic_status);
    assert(update_diagnostics(&b,app,HidNpadButton_L) && b.test_stage==BR_TEST_OUTCOMES-1);
    for (unsigned i=0;i<4;i++) assert(update_diagnostics(&b,app,HidNpadButton_R));
    store_fails=true;
    assert(update_diagnostics(&b,app,HidNpadButton_A) && store_calls==1 && !view_calls && !b.diagnostic_ok && b.test_stage==4);
    store_fails=false;
    assert(update_diagnostics(&b,app,HidNpadButton_A) && store_calls==2 && view_calls==1 && b.diagnostic_ok && !b.test_stage);
    assert(strstr(recorded_test,"LayeredFS  ·  Reached gameplay|Switch 2  ·  NUP") &&
           strstr(recorded_test,"Host 00000000000000AA  ·  BreRun " IZ_NUP_VERSION));
    assert(update_diagnostics(&b,app,HidNpadButton_R));
    assert(update_diagnostics(&b,app,HidNpadButton_B|HidNpadButton_A) && b.dialog==DIALOG_DIAGNOSTICS && store_calls==2);
    b.options_game=(Entry){.name="Edition",.title_id=UINT64_C(0x0100000000010000),.switch2_edition=true,
                           .layered_only=true,.display_version="2.4",.package_version=9};
    expected_test_title=b.options_game.title_id;
    b.host_program_id=0xbb;
    assert(update_diagnostics(&b,app,HidNpadButton_A) && !b.test_stage && b.test_layered);
    assert(update_diagnostics(&b,app,HidNpadButton_A) && store_calls==2);
    for (unsigned i=0;i<6;i++) assert(update_diagnostics(&b,app,HidNpadButton_R));
    assert(update_diagnostics(&b,app,HidNpadButton_A) && store_calls==3 && b.diagnostic_ok);
    assert(strstr(recorded_test,"0100000000010000|Edition  ·  LayeredFS  ·  Reloaded save|Switch 2  ·  RomFS") &&
           strstr(recorded_test,"Library 2.4 (rev 9)|Host 00000000000000BB  ·  BreRun " IZ_NUP_VERSION));
    assert(update_diagnostics(&b,app,HidNpadButton_A) && store_calls==3);
    b.dialog=DIALOG_GAME_LOG;
    b.options_game=(Entry){0};
    assert(diagnostic_available(&b.options_game,DIAG_TESTS));
    report_shortcut_count=0;
    draw_report_footer(&b);
    assert(report_shortcut_count==2);
    assert(update_diagnostics(&b,app,HidNpadButton_A) && store_calls==3);
}
static void check_direct_diagnostic_visibility(void) {
    Entry game = loose;
    game.title_id = UINT64_C(0x0400486024dec000);
    assert(diagnostic_available(&nup, DIAG_PREVIOUS_CRASH));
    assert(diagnostic_available(&game, DIAG_PREVIOUS_CRASH));
    assert(!diagnostic_available(&switch1, DIAG_PREVIOUS_CRASH));
    assert(!diagnostic_available(&prepared, DIAG_PREVIOUS_CRASH));
    assert(diagnostic_available(&switch1, DIAG_CRASH));
    assert(diagnostic_available(&nup, DIAG_PREVIOUS_GAME_LOG));
    assert(diagnostic_available(&game, DIAG_PREVIOUS_GAME_LOG));
    assert(!diagnostic_available(&switch1, DIAG_PREVIOUS_GAME_LOG));
    assert(!diagnostic_available(&prepared, DIAG_PREVIOUS_GAME_LOG));
    game.incomplete = true;
    assert(!diagnostic_available(&game, DIAG_PREVIOUS_GAME_LOG));
    game.incomplete = false;
    game.needs_exefs = true;
    assert(!diagnostic_available(&game, DIAG_PREVIOUS_GAME_LOG));

    game = (Entry){0};
    assert(!diagnostic_available(&game, DIAG_CRASH));
    assert(!diagnostic_available(&game, DIAG_PREVIOUS_CRASH));
    assert(!diagnostic_available(&game, DIAG_PREVIOUS_GAME_LOG));
    assert(diagnostic_available(&game, DIAG_LAUNCH_LOG));
}

static void check_romfs_launch_routes(void) {
    const char *path = "sdmc:/Games/loose";
    Entry game = loose;
    game.title_id = UINT64_C(0x0400486024dec000);
    Browser b = {0};
    const unsigned previews_before = preview_calls;
    open_layered(&b, app, path, &game, false);
    assert(direct_calls == 1 && preview_calls == previews_before);
    assert(b.exit_requested && b.dialog == DIALOG_NONE);

    b = (Browser){0};
    launch_method = IZ_LAYERED_DIRECT;
    direct_error = true;
    open_layered(&b, app, path, &game, false);
    assert(direct_calls == 2 && preview_calls == previews_before);
    assert(!b.exit_requested && b.dialog == DIALOG_LAUNCH_ERROR);
    direct_error = false;

    b = (Browser){0};
    launch_method = IZ_LAYERED_ENABLED;
    open_layered(&b, app, path, &game, false);
    assert(direct_calls == 2 && !b.exit_requested && b.dialog == DIALOG_LAYERED);
    assert(b.layered.preview_ready && preview_calls == previews_before + 1 && saved_layered_starts == 1);

    b = (Browser){0};
    launch_method = IZ_LAYERED_AUTO;
    game.layered_only = true;
    open_layered(&b, app, path, &game, false);
    assert(!b.layered.direct && direct_calls == 2 && layered_starts == 0 && b.dialog == DIALOG_LAYERED_WAIT);

    b = (Browser){0};
    game.layered_only = false;
    game.title_id = UINT64_C(0x0100486024dec000);
    open_layered(&b, app, path, &game, false);
    assert(b.layered.direct && direct_calls == 2 && b.dialog == DIALOG_LAYERED);

    game.layered_only = true;
    const unsigned before_prepared = open_calls;
    b = (Browser){0};
    open_layered(&b, app, path, &game, false);
    assert(b.dialog == DIALOG_LAYERED_WAIT && !b.layered_work.settings_only && open_calls == before_prepared + 1);
    assert(b.layered_work.entry.title_id == game.title_id && direct_calls == 2);
    b = (Browser){.dialog = DIALOG_OPTIONS, .game_option = GAME_OPTION_LAUNCH};
    open_layered(&b, app, path, &game, true);
    assert(b.dialog == DIALOG_LAYERED_WAIT && b.layered_work.settings_only && open_calls == before_prepared + 2);

    game.layered_only = false;
    b = (Browser){.dialog = DIALOG_OPTIONS, .game_option = GAME_OPTION_LAUNCH};
    game.switch2_edition = true;
    open_layered(&b, app, path, &game, true);
    assert(b.layered.settings_only && direct_calls == 2 && b.dialog == DIALOG_LAYERED);
    b = (Browser){0};
    open_layered(&b, app, path, &game, false);
    assert(direct_calls == 3 && b.exit_requested && b.dialog == DIALOG_NONE);

    b = (Browser){.dialog = DIALOG_NUP_PREPARE};
    game.title_id = UINT64_C(0x0400486024dec000);
    game.layered_only = true;
    game.switch2_edition = false;
    launch_method = IZ_LAYERED_DIRECT;
    const unsigned before_nup = preview_calls;
    open_layered(&b, app, path, &game, false);
    assert(layered_starts == 0 && direct_calls == 3 && preview_calls == before_nup);
    assert(b.dialog == DIALOG_LAYERED_WAIT && b.layered_parent == DIALOG_NUP_PREPARE && !b.exit_requested);
    b.layered = (IzLayeredSession){.prepared_switch2=true,.settings_only=true,.screen=IZ_LFS_SETTINGS};
    b.game_option = GAME_OPTION_LAUNCH;
    open_selected_layered_section(&b, app);
    assert(b.layered.cursor == IZ_LAYERED_DONOR_ROW && iz_layered_row_visible(&b.layered, b.layered.cursor));
    b.game_option = GAME_OPTION_SAVES;
    open_selected_layered_section(&b, app);
    assert(b.layered.screen == IZ_LFS_SAVED_DATA && b.layered.cursor == IZ_LAYERED_SLOT_ROW);

    launch_method = IZ_LAYERED_AUTO;
    b = (Browser){.view=VIEW_LIBRARY};
    game.layered_only=false;
    open_game_options(&b,&game,false);
    assert(can_try_layered(&b) && input(&b,HidNpadButton_ZL));
    assert(b.dialog==DIALOG_LAYERED_WAIT && b.layered_parent==DIALOG_OPTIONS && b.layered_work.entry.layered_only);
    assert(!b.layered_work.settings_only && !b.options_game.layered_only && direct_calls==3);
    Entry pkg=nup;pkg.title_id=game.title_id;
    open_game_options(&b,&pkg,false);
    assert(input(&b,HidNpadButton_ZL) && b.dialog==DIALOG_NUP_PREPARE && nup_intent==NUP_INTENT_PLAY);
    open_game_options(&b,&switch1,false);
    assert(!can_try_layered(&b) && !input(&b,HidNpadButton_ZL));
    Entry classic=switch1;
    classic.title_id=UINT64_C(0x0100000000300000);
    classic.needs_exefs=true;
    strcpy(classic.name,"Games/Title.nsp");
    open_game_options(&b,&classic,false);
    assert(game_option_available(&switch1,GAME_OPTION_UPDATES));
    b.layered=(IzLayeredSession){.id=classic.title_id,.nsz=true,.settings_only=true,.screen=IZ_LFS_SETTINGS};
    open_selected_layered_section(&b,app);
    assert(!iz_layered_row_visible(&b.layered,IZ_LAYERED_MODS_ROW));
    assert(!iz_layered_row_visible(&b.layered,IZ_LAYERED_SAVED_DATA_ROW));
    b.layered.external.title=classic.title_id;
    assert(iz_layered_row_visible(&b.layered,IZ_LAYERED_MODS_ROW));
    assert(iz_layered_row_visible(&b.layered,IZ_LAYERED_SAVED_DATA_ROW));
    b.layered=(IzLayeredSession){0};
    assert(!game_option_visible(&b,GAME_OPTION_DIRECT1)); // Library has ZL
    b.view=VIEW_FILES;
    assert(game_option_visible(&b,GAME_OPTION_DIRECT1));
    b.game_option=GAME_OPTION_DIRECT1;
    assert(input(&b,HidNpadButton_A) && direct1_calls==1);
    b.view=VIEW_LIBRARY;
    Entry compressed=classic;
    strcpy(compressed.name,"Games/Test.nsz");
    open_game_options(&b,&compressed,false);
    assert(!game_option_visible(&b,GAME_OPTION_DIRECT1)); // Library has ZL
    b.view=VIEW_FILES;
    assert(game_option_visible(&b,GAME_OPTION_DIRECT1));
    b.game_option=GAME_OPTION_DIRECT1;
    assert(input(&b,HidNpadButton_A) && direct1_calls==2);
    b.view=VIEW_LIBRARY;
    open_game_options(&b,&compressed,true);
    assert(!game_option_visible(&b,GAME_OPTION_DIRECT1));
    open_game_options(&b,&classic,false);
    assert(game_option_visible(&b,GAME_OPTION_CONTENT) && !game_option_visible(&b,GAME_OPTION_UPDATES));
    b.game_option=GAME_OPTION_UPDATES;
    assert(game_option_visible(&b,GAME_OPTION_IPS));
    assert(game_option_visible(&b,GAME_OPTION_UPDATES));
    assert(input(&b,HidNpadButton_A) && b.dialog==DIALOG_SWITCH_CONTENT);
    open_game_options(&b,&classic,false);
    b.game_option=GAME_OPTION_LAUNCH;
    b.original_global_settings.layered1=true;
    assert(can_try_direct1(&b) && input(&b,HidNpadButton_ZL) && direct1_calls==3);
    b.original_global_settings.layered1=false;
    direct1_calls=2;
    open_game_options(&b,&classic,false);
    b.game_option=GAME_OPTION_LAUNCH;
    assert(can_try_direct1(&b) && input(&b,HidNpadButton_ZL) && direct1_calls==2);
    assert(b.dialog==DIALOG_LAYERED_WAIT && !b.layered_work.settings_only && b.layered_work.entry.switch1);
    open_game_options(&b,&classic,false);
    b.game_option=GAME_OPTION_SAVES;
    assert(input(&b,HidNpadButton_A) && b.dialog==DIALOG_SWITCH_SAVES);
    b.original_global_settings.layered1=true;
    open_game_options(&b,&classic,false);
    b.game_option=GAME_OPTION_SAVES;
    assert(input(&b,HidNpadButton_A) && b.dialog==DIALOG_LAYERED_WAIT && b.layered_work.settings_section==GAME_OPTION_SAVES);
    open_game_options(&b,&classic,false);
    b.game_option=GAME_OPTION_SAVES;
    assert(input(&b,HidNpadButton_R) && b.dialog==DIALOG_SWITCH_SAVES);
    b.original_global_settings.layered1=false;
    open_game_options(&b,&loose,false);
    assert(input(&b,HidNpadButton_A) && b.layered.screen==IZ_LFS_SETTINGS);
    assert(!iz_layered_row_visible(&b.layered,IZ_LAYERED_SAVED_DATA_ROW) && !iz_layered_row_visible(&b.layered,IZ_LAYERED_MODS_ROW));
    layered_back(&b);
    assert(b.dialog==DIALOG_OPTIONS && input(&b,HidNpadButton_Down) && b.game_option==GAME_OPTION_SAVES);
    assert(input(&b,HidNpadButton_R) && b.dialog==DIALOG_LAYERED && b.layered.screen==IZ_LFS_SAVED_DATA);
    layered_back(&b);
    assert(b.dialog==DIALOG_OPTIONS && b.game_option==GAME_OPTION_SAVES);
    assert(input(&b,HidNpadButton_A) && b.dialog==DIALOG_SWITCH_SAVES);
    strcpy(classic.name,"Games/Card.xci.001");
    assert(game_option_available(&classic,GAME_OPTION_UPDATES));
    classic.title_id=0;
    assert(game_option_available(&classic,GAME_OPTION_UPDATES));
    assert(switch1_can_direct(&classic));
    classic.incomplete=true;
    assert(!switch1_can_direct(&classic));
    classic=prepared;
    classic.title_id=UINT64_C(0x0100000000300000);
    assert(!switch1_can_direct(&classic));
    classic.switch2_edition=false;
    assert(switch1_can_direct(&classic) && !switch1_can_direct(&nup));
    open_game_options(&b,&game,true);
    assert(!can_try_layered(&b));
    game.needs_exefs=true;open_game_options(&b,&game,false);
    assert(!can_try_layered(&b));
}

static void mods_return_from_launch(void) {
    Browser b = {.dialog = DIALOG_LAYERED, .layered_entry = switch1};
    b.layered.screen = IZ_LFS_CHOOSE_DONOR;
    b.layered.cursor = 3;
    b.layered.nsz = true;
    b.layered.id = switch1.title_id;
    b.layered.settings.slot = 4;
    strcpy(b.layered.name, "Title");
    open_layered_game_options(&b);
    b.game_option = GAME_OPTION_MODS;
    const unsigned before = preview_calls;
    assert(input(&b, HidNpadButton_A) && b.layered.screen == IZ_LFS_MODSETS);
    assert(!b.layered.history_count && preview_calls == before);
    iz_layered_show(&b.layered, IZ_LFS_ATMOSPHERE);
    layered_back(&b);
    assert(b.layered.screen == IZ_LFS_MODSETS && b.dialog == DIALOG_LAYERED);
    layered_back(&b);
    assert(b.dialog == DIALOG_OPTIONS && b.options_from_layered);
    assert(b.layered.screen == IZ_LFS_CHOOSE_DONOR && b.layered.cursor == 3 && b.layered.settings.slot == 4);
    assert(input(&b, HidNpadButton_B) && b.dialog == DIALOG_OPTIONS && b.game_option==GAME_OPTION_CONTENT);
    assert(input(&b, HidNpadButton_B) && b.dialog == DIALOG_LAYERED);
}

int main(void) {
    shortcut_actions();
    launch_error_tools();
    page_matrix();
    actions();
    layered_return();
    mods_return_from_launch();
    held_and_confirmation();
    unicode_title();
    check_romfs_launch_routes();
    check_profile_selection();
    check_crash_profile_retry();
    check_direct_diagnostic_visibility();
    check_compatibility_keys();
}
'''
with tempfile.TemporaryDirectory() as work:
    src, exe = Path(work) / 'test.c', Path(work) / 'test'
    src.write_text(code)
    subprocess.run(['cc', '-std=c17', '-Wall', '-Wextra', '-Werror', '-Isrc', '-DIZ_SHORTCUT_ROOT="sd"',
                    '-fsanitize=address,undefined', '-no-pie', src, 'src/shortcut_catalog.c', '-lcrypto', '-o', exe],
                   cwd=repo, check=True)
    subprocess.run([exe], cwd=work, check=True)
print('IZ2S shortcut buttons passed for NUP and Switch archives, including readback, duplicate entries and global settings isolation.')
print('Game Options: both pages, supported formats, English labels with UTF-8 game titles, held inputs, LayeredFS return and confirmation boundaries passed.')
print('Switch 2 RomFS: Automatic and Direct skip LayeredFS preview, explicit LayeredFS and settings entry remain available.')
print('Direct crash retry: current report eligibility, existing picker, host gate, cancel, queue failure, export and back priority passed.')
