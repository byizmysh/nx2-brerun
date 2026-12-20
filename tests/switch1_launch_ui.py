"""Exercise the browser's Switch 1 open, import-completion and back actions on the host."""
import os
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
source = (root / "src/layered/input.inc").read_text()
session = (root / "src/layered/session.c").read_text()


def section(data, start, end):
    offset = data.index(start)
    return data[offset:data.index(end, offset)]


def open_case(function):
    return section(source[source.index(function):], "        case LAYERED_OPEN:", "            break;") + "            break;\n"


code = r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "display_text.h"
#include "layered/session.h"

enum { LAYERED_OPEN, IZ_HOST_SWITCH1 = 1, DIALOG_LAYERED = 2, HidNpadButton_B = 4,
       IZ_HOST_SWITCH2, LAYERED_PREVIEW, LAYERED_LAUNCH, LAYERED_EXTERNAL_CHECK, LAYERED_RETURN_FILES, LAYERED_SPACE, LAYERED_DONORS,
       HidNpadButton_A = 1, grid_up = 8, grid_down = 16, HidNpadButton_AnyLeft = 32, HidNpadButton_AnyRight = 64 };
typedef struct { uint64_t title_id; bool switch1, switch2_edition, loose, collection; uint64_t bytes; } Entry;
void lfs_support(LfsSupport *out) { *out=(LfsSupport){.usable=1}; }
static bool game_is_switch2(const Entry *e) { return e->title_id >> 56 == 4; }
typedef struct { int action; unsigned settings_section; bool settings_only; const char *self, *path; Entry entry; } Work;
typedef struct {
    IzLayeredSession layered;
    int dialog, layered_parent, host_platform;
    unsigned game_option;
    size_t count;
    Entry layered_entry, *items;
    uint64_t host_program_id;
    bool transfer_refresh;
    struct { bool active; } layered_options;
} Browser;
static int starts, picks, settings_opened, returns, cleared, reviews;
static void notice(Browser *b, const char *s) { (void)b; (void)s; }
static bool previous_copy;
static const char *typed = "";
typedef int SwkbdConfig;
typedef int Result;
#define R_FAILED(rc) ((rc) != 0)
static int swkbdCreate(SwkbdConfig *config, int words) { (void)config; (void)words; return 0; }
static void swkbdConfigMakePresetDefault(SwkbdConfig *config) { (void)config; }
static void swkbdConfigSetHeaderText(SwkbdConfig *config, const char *text) { (void)config; (void)text; }
static int swkbdShow(SwkbdConfig *config, char *out, size_t size) {
    (void)config; snprintf(out,size,"%s",typed); return 0;
}
static void swkbdClose(SwkbdConfig *config) { (void)config; }
size_t iz_return_count(void) { return 1; }
void iz_return_clear(void) { ++cleared; }
const char *iz_return_choice(size_t index) { return index == 0 ? "sdmc:/Games/Original" : NULL; }
bool iz_return_new_home(const char *name,char out[256]) {
    if (strcmp(name,"Recovered")) return false;
    strcpy(out,"sdmc:/nx2-brerun/games/Recovered"); return true;
}

static uint64_t saved_donor;
static IzLayeredScreen unpack_result;
static const char *display_name(Entry *entry) { return entry->title_id ? "Game" : "Archive"; }
void iz_layered_open(IzLayeredSession *l, const char *app, const char *path, const char *name,
                     uint64_t id, bool archive, bool direct, bool nsz) {
    (void)app; (void)name;
    assert(!archive && !direct && nsz == !strcmp(path, "game.nsz"));
    l->nsz = nsz;
    l->id = id;
    l->screen = IZ_LFS_SETTINGS;
    strcpy(l->folder, "prepared");
}
void iz_layered_open_member(IzLayeredSession *l,const char *app,const char *path,const char *name,uint64_t id) {
    assert(!strcmp(path,"collection.xci"));
    iz_layered_open(l,app,"game.nsz",name,id,false,false,true);
    l->member=id;
}
static int iz_program_platform(uint64_t id) { return id >> 56; }
static bool host_blocks_game(Browser *b, Entry *e) { (void)b; (void)e; return false; }
static void show_switch2_host_required(Browser *b, const char *n) { (void)b; (void)n; assert(0); }
static void queue_direct(Browser *b,const char *s,const char *p,uint64_t id,const uint64_t profile[2]) {
    (void)b;(void)s;(void)p;(void)id;(void)profile;assert(0);
}
static void layered_choose_archive(Browser *b,const char *s,int i) { (void)b;(void)s;(void)i;assert(0); }
static void start_layered_work(Browser *b,const char *s,int a) { (void)s;
    if (a==LAYERED_DONORS) { ++picks; return; }
    if (a==LAYERED_SPACE) { ++reviews; iz_layered_show(&b->layered,b->layered.space_screen); return; }
    if (a==LAYERED_RETURN_FILES) { ++returns; return; }
    assert(a==LAYERED_PREVIEW || a==LAYERED_LAUNCH);++starts; }
static void layered_pick_donor(Browser *b, const char *self) { (void)b; (void)self; ++picks; }
enum { DIALOG_ARCHIVES=90 };
static void archive_prepare_next(Browser *b,const char *s){ (void)b;(void)s;assert(0); }
static void open_selected_layered_section(Browser *b, const char *self) { assert(b->layered.settings_only && self); ++settings_opened; }
static void choose_another_donor(Browser *b,const char *self,const char *why) { assert(*why);layered_pick_donor(b,self); }
static void layered_settings_changed(IzLayeredSession *l) { l->preview_ready=false; }
bool iz_layered_settings_write(const char *p,const IzLayeredSettings *s) { assert(*p);saved_donor=s->donor;return true; }
void iz_layered_measure_import(IzLayeredSession *l,const char *s) { (void)s;iz_layered_show(l,IZ_LFS_EXTRACTING); }
void iz_layered_log_step(const IzLayeredSession *l,const char *a,const char *s,const char *r) { (void)l;(void)a;(void)s;(void)r; }
int iz_layered_archive_games(const char *p,const char *k,IzLayeredArchiveEntry *t,size_t c,char *e,size_t s) { (void)p;(void)k;(void)t;(void)c;(void)e;(void)s;return 0; }
bool iz_layered_switch_size(const char *p,uint64_t r,uint64_t *b) { (void)p;*b=r;return true; }
bool iz_layered_free_space(uint64_t *b) { *b=999;return true; }
bool iz_layered_previous_switch(const char *p,uint64_t i,IzSwitchCopy *c) { (void)p;(void)i;(void)c;return previous_copy; }
void iz_home_catalog_close(void) { assert(0); }
int iz_modsets_count(void) { assert(0); return 0; }
static void close_layered_options_editor(Browser *b) { (void)b; assert(0); }
static bool awake;
static void appletSetAutoSleepDisabled(bool disabled) { awake=disabled; }
bool iz_layered_update_unpack(IzLayeredSession *l, const char *app, bool cancelled) {
    (void)app; l->extraction.cancelled = cancelled; l->screen = unpack_result; return true;
}
'''
code += section(session, "void iz_layered_show(", "void iz_layered_choose_archive(")
code += section(source, "static void layered_note(", "static bool save_mod_edits(")
code += section(source, "static void layered_end_clean(IzLayeredSession *l);", "static void layered_pick_donor(")
code += section(source, "static void layered_end_clean(IzLayeredSession *l) {", "static void read_layered_donors(")
code += section(source, "static void review_preparation_space(", "static void layered_choose_archive(")
code += section(source, "static void layered_request_start(Browser *b, const char *self) {", "static void open_layered(")
code += section(source, "static void layered_pick_donor(Browser *b, const char *self) {", "static void layered_settings_changed(").replace("layered_pick_donor(", "open_donor_picker(")
code += "static void choose(Browser *b,int keys) { IzLayeredSession *l=&b->layered; const char *self=\"app\"; const bool launch=l->nsz&&!l->settings_only, accept=keys==1; const int grid_up=8, grid_down=16;switch(l->screen) {\n"
code += section(source, "        case IZ_LFS_CHOOSE_DONOR: {", "        case IZ_LFS_CHOOSE_ARCHIVE:")
code += section(source, "        case IZ_LFS_DONOR_ERROR:", "        case IZ_LFS_SETTINGS:")
code += "        default: assert(0); } }\n"
code += "static void open_game(Browser *b, Work *work) { IzLayeredSession *l=&b->layered; switch(work->action) {\n"
code += open_case("static void run_layered_work(") + "} }\n"
code += "static void opened(Browser *b, Work *work) { IzLayeredSession *l=&b->layered; const char *self=work->self; switch(work->action) {\n"
code += open_case("    if (work->back_requested)") + "} }\n"
code += "static bool finish_import(Browser *b, unsigned keys) { IzLayeredSession *l=&b->layered; const char *self=\"app\";\n"
code += section(source[source.index("static bool update_layered("):], "    if (l->screen == IZ_LFS_EXTRACTING)", "    if ((keys & HidNpadButton_B)")
code += "return false; }\n"
code += r'''
int main(void) {
    {
        Browser menu={0};
        IzLayeredSession *l=&menu.layered;
        l->nsz=l->settings_only=true;
        l->support.usable=1;
        l->settings.method=IZ_LAYERED_ENABLED;
        assert(iz_layered_donor_candidates(l));
        open_donor_picker(&menu,"app");
        assert(picks==1 && !awake && !l->pick_after_measure);
        l->settings_only=false;
        open_donor_picker(&menu,"app");
        assert(picks==1 && awake && l->pick_after_measure && l->screen==IZ_LFS_EXTRACTING);
        l->settings_only=true;
        l->import_bytes=1;
        assert(!iz_layered_donor_candidates(l));
        l->import_bytes=0;
        strcpy(l->nsz_cache,"prepared");
        assert(!iz_layered_donor_candidates(l));
        awake=false;
    }
    for (unsigned mode = IZ_DONOR_AUTO; mode <= IZ_DONOR_TITLE; ++mode)
    for (int host = 0; host <= 1; ++host)
    for (int edit = 0; edit <= 1; ++edit)
    for (int ask = 0; ask <= 1; ++ask) {
        Browser b = {.host_platform = host, .host_program_id = 12, .dialog = DIALOG_LAYERED};
        IzLayeredSession *l = &b.layered;
        l->settings = (IzLayeredSettings){.mode = mode, .donor = mode == IZ_DONOR_TITLE ? 44 : 0, .ask = ask};
        l->support.usable = 1;
        Work work = {.action = LAYERED_OPEN, .self = "app", .path = "game.nsz",
                     .entry = {.title_id=0x0100001234567000ULL, .switch1=true}, .settings_only = edit};
        if (ask) { work.entry.collection=true; work.path="collection.xci"; }
        starts = picks = 0;
        open_game(&b, &work);
        if (ask) assert(l->member==work.entry.title_id);
        opened(&b, &work);
        assert(starts == (!edit && mode==IZ_DONOR_TITLE) && picks == (!edit && mode!=IZ_DONOR_TITLE));
        assert(iz_layered_uses_host(l) == (!edit && host && (mode == IZ_DONOR_AUTO || mode == IZ_DONOR_CURRENT)));
        assert(l->settings.mode == mode && l->settings.donor == (mode == IZ_DONOR_TITLE ? 44u : 0u));
        assert(iz_layered_row_visible(l, IZ_LAYERED_START_ROW) == !edit);
        assert(!iz_layered_row_visible(l, IZ_LAYERED_METHOD_ROW) && !iz_layered_row_visible(l, IZ_LAYERED_ASK_ROW));
        int first = IZ_LAYERED_DONOR_ROW;
        if (edit) {
            for (int row = 0; row < first; ++row) assert(!iz_layered_row_visible(l, row));
            assert(IZ_LAYERED_SAVED_DATA_ROW == first + 1 && iz_layered_row_visible(l, IZ_LAYERED_SAVED_DATA_ROW));
            assert(!iz_layered_row_visible(l, IZ_LAYERED_SD_ROW) && !iz_layered_row_visible(l, IZ_LAYERED_SLOT_ROW));
        }
        iz_layered_show(l, IZ_LFS_CHOOSE_DONOR);
        layered_back(&b);
        assert(b.dialog == (edit ? DIALOG_LAYERED : b.layered_parent));

        b.dialog = DIALOG_LAYERED;
        starts = picks = 0;
        iz_layered_show(l, IZ_LFS_EXTRACT);
        iz_layered_show(l, IZ_LFS_EXTRACTING);
        unpack_result = IZ_LFS_SETTINGS;
        assert(finish_import(&b, 0) && b.transfer_refresh);
        assert(starts == (!edit && mode==IZ_DONOR_TITLE) && picks == (!edit && mode!=IZ_DONOR_TITLE));
        assert(l->history_count == 0 && b.dialog == DIALOG_LAYERED);
        starts = 0;
        iz_layered_show(l, IZ_LFS_EXTRACTING);
        unpack_result = IZ_LFS_MESSAGE;
        assert(finish_import(&b, 0) && !starts);
        assert(l->screen == (edit ? IZ_LFS_MESSAGE : mode==IZ_DONOR_TITLE ? IZ_LFS_DONOR_ERROR : IZ_LFS_GAME_ERROR));
        layered_back(&b);
        assert(b.dialog == (edit ? DIALOG_LAYERED : b.layered_parent));

        b.dialog = DIALOG_LAYERED;
        iz_layered_show(l, IZ_LFS_EXTRACTING);
        assert(finish_import(&b, HidNpadButton_B) && !starts);
        assert(b.dialog == (edit ? DIALOG_LAYERED : b.layered_parent));
    }
    for (int edit = 0; edit <= 1; ++edit) {
        Browser prepared = {.dialog = DIALOG_LAYERED};
        IzLayeredSession *l = &prepared.layered;
        l->settings = (IzLayeredSettings){.ask = true, .method = IZ_LAYERED_DIRECT, .donor = 44, .mode = IZ_DONOR_TITLE};
        l->support.usable = true;
        Work work = {.action = LAYERED_OPEN, .self = "app", .path = "game folder",
                     .entry.title_id = 0x0100001234567000ULL, .entry.loose = true, .settings_only = edit};
        starts = picks = settings_opened = 0;
        open_game(&prepared, &work);
        assert(l->prepared_switch1 && !l->nsz && l->settings.method == IZ_LAYERED_ENABLED);
        assert(l->settings.donor == 44 && !iz_layered_row_visible(l, IZ_LAYERED_ASK_ROW));
        opened(&prepared, &work);
        assert(starts == !edit && !picks && settings_opened == edit);
        assert(l->settings_only == !!edit);
        if (!edit) {
            l->preview_ready = true;
            strcpy(l->preview.why, "Configured donor is unavailable.");
            layered_request_start(&prepared, "app");
            assert(picks == 1 && starts == 1);
            iz_layered_show(l, IZ_LFS_CHOOSE_DONOR);
            layered_back(&prepared);
            assert(prepared.dialog == prepared.layered_parent);
            l->support.usable = false;
            strcpy(l->support.why, "Enable LayeredFS.");
            layered_request_start(&prepared, "app");
            assert(l->screen == IZ_LFS_GAME_ERROR && starts == 1 && picks == 1);
        }
    }
    {
        Browser menu={0};
        IzLayeredSession *native=&menu.layered;
        native->id=UINT64_C(0x0400486024dec000);
        native->metadata.kind=2;
        native->settings_only=true;
        native->settings.mode=IZ_DONOR_TITLE;
        native->settings.pinned_donor=true;
        native->settings.donor=UINT64_C(0x040012f028bc2000);
        native->donor_count=36;
        native->donors[4]=UINT64_C(0x010013c00e930000);
        native->donor_users[4]=(LfsStartupUser){.current=1,.family=LFS_FAMILY_EDITION,.blocked=LFS_DONOR_EDITION_UNKNOWN};
        iz_layered_show(native,IZ_LFS_CHOOSE_DONOR);
        native->cursor=IZ_DONOR_CURRENT;
        choose(&menu,1);
        assert(native->settings.mode==IZ_DONOR_TITLE && native->settings.pinned_donor &&
               native->settings.donor==UINT64_C(0x040012f028bc2000));
        assert(strstr(native->message,"Edition not verified"));
        iz_layered_show(native,IZ_LFS_CHOOSE_DONOR);
        native->cursor=7;
        choose(&menu,HidNpadButton_AnyRight);assert(native->cursor==16);
        choose(&menu,HidNpadButton_AnyLeft);assert(native->cursor==7);
        choose(&menu,1);assert(strstr(native->message,"Edition not verified"));
        assert(native->settings.donor==UINT64_C(0x040012f028bc2000));
        native->donor_users[4].blocked=LFS_DONOR_OK;
        native->donor_count=5;
        for(int i=0;i<4;i++) native->donor_users[i].blocked=LFS_DONOR_MISSING;
        assert(!iz_layered_donor_block(native,IZ_DONOR_AUTO) && !iz_layered_donor_block(native,IZ_DONOR_RANDOM));
        native->donor_users[4].low_memory=1;
        assert(iz_layered_donor_block(native,IZ_DONOR_AUTO) && iz_layered_donor_block(native,IZ_DONOR_RANDOM));
        native->donor_users[4].low_memory=0;
        iz_layered_show(native,IZ_LFS_CHOOSE_DONOR);native->cursor=7;choose(&menu,1);
        assert(native->settings.mode==IZ_DONOR_TITLE && native->settings.pinned_donor &&
               native->settings.donor==native->donors[4] && !iz_layered_prefer_running(native));
        iz_layered_show(native,IZ_LFS_CHOOSE_DONOR);native->cursor=IZ_DONOR_CURRENT;choose(&menu,1);
        assert(native->settings.mode==IZ_DONOR_CURRENT && !native->settings.pinned_donor);
        native->donor_users[0]=(LfsStartupUser){.family=LFS_FAMILY_NATIVE};
        iz_layered_show(native,IZ_LFS_CHOOSE_DONOR);
        native->cursor=IZ_DONOR_AUTO;
        choose(&menu,1);
        assert(native->settings.mode==IZ_DONOR_AUTO && !native->settings.pinned_donor && !native->settings.donor);
    }
    Browser b={0}; IzLayeredSession *l=&b.layered;
    l->nsz=true; l->support.usable=1; l->donor_count=2; l->donors[0]=42; l->donors[1]=65;
    strcpy(l->data,"slot"); strcpy(l->folder,"ready");
    iz_layered_show(l,IZ_LFS_CHOOSE_DONOR); l->cursor=0; picks=starts=0;
    choose(&b,1); assert(saved_donor==42 && starts==1 && picks==0 && iz_layered_has_donor(l));
    strcpy(l->message,"A donor save path exceeds the audit limit."); layered_launch_error(l);
    assert(l->screen==IZ_LFS_DONOR_ERROR); choose(&b,1); assert(picks==1 && starts==1);
    iz_layered_show(l,IZ_LFS_CHOOSE_DONOR); l->cursor=1;
    choose(&b,1); assert(saved_donor==65 && starts==2 && picks==1);
    layered_request_start(&b,"app"); assert(starts==3 && picks==1 && reviews==0);
    l->preview_ready=true; l->save_folder_unavailable=true; l->preview.choose_again=1;
    strcpy(l->preview.why,"Check the slot on microSD, then try again.");
    layered_request_start(&b,"app");
    assert(starts==3 && picks==1 && l->screen==IZ_LFS_MESSAGE && !strcmp(l->message,l->preview.why));
    l->preview_ready=false;
    l->folder[0]=0; l->import_bytes=8;
    layered_request_start(&b,"app"); assert(starts==3 && reviews==1 && l->screen==IZ_LFS_EXTRACT);
    previous_copy=true;
    layered_request_start(&b,"app"); assert(starts==3 && reviews==2 && l->screen==IZ_LFS_CONFIRM_COPY);
    b.dialog=DIALOG_LAYERED; l->screen=IZ_LFS_RETURN_SELECT; l->cursor=0;
    assert(finish_import(&b,grid_down) && l->cursor==1);
    assert(finish_import(&b,HidNpadButton_A) && l->screen==IZ_LFS_RETURN_CONFIRM && !l->return_new);
    assert(!strcmp(l->return_home,"sdmc:/Games/Original") && !returns);
    assert(finish_import(&b,HidNpadButton_B) && l->screen==IZ_LFS_RETURN_SELECT && !returns);
    assert(finish_import(&b,HidNpadButton_B) && b.dialog==b.layered_parent && cleared==1 && !returns);
    b.dialog=DIALOG_LAYERED; l->screen=IZ_LFS_RETURN_SELECT; l->cursor=0;
    assert(finish_import(&b,HidNpadButton_A) && l->screen==IZ_LFS_RETURN_SELECT && !returns);
    typed="invalid/path";
    assert(finish_import(&b,HidNpadButton_A) && l->screen==IZ_LFS_RETURN_SELECT && !returns);
    typed="Recovered";
    assert(finish_import(&b,HidNpadButton_A) && l->screen==IZ_LFS_RETURN_CONFIRM && l->return_new);
    assert(!strcmp(l->return_home,"sdmc:/nx2-brerun/games/Recovered"));
    assert(finish_import(&b,HidNpadButton_A) && returns==1);
    puts("Switch 1 browser: archive donor flow, prepared RomFS launch without settings, manual settings, donor fallback and cancel passed.");
}
'''

with tempfile.TemporaryDirectory(prefix="brerun-launch-ui-") as temp:
    directory = Path(temp)
    (directory / "ui.c").write_text(code)
    executable = directory / "ui"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-I" + str(root / "src"), str(directory / "ui.c"), "-o", str(executable)], check=True)
    subprocess.run([executable], check=True)
