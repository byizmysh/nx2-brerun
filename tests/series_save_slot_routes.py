"""Verify the live SD slot through the launch request, game card and space reader."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
session = (repo / "src/layered/session.c").read_text()
flow = (repo / "src/layered/upstream/lfs_run.c").read_text()


def section(source, first, following):
    start = source.index(first)
    return source[start:source.index(following, start)]


code = r'''
#include "game_card.h"
#include "layered/host_donor.h"
#include "layered/save_audit.h"
#include "layered/save_slot.h"
#include "layered/switch_dlc.h"
#include "layered/session.h"
#include "settings.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/stat.h>

#define TITLE UINT64_C(0x0100000000001000)
#define DONOR UINT64_C(0x0100000000002000)

// Only the package reader is simulated. The launch request must keep the
// selected save route even when a provider has a matching add-on.
bool iz_dlc_for_launch(const char *source,const char *data,uint64_t id,IzDlcRequest *job,
                       IzAddonCatalog *out,char *error,size_t room) {
    (void)source; (void)error; (void)room;
    assert(id==TITLE && *data && job);
    *out=(IzAddonCatalog){.path="/fixture/dlc/aoc",.ids={1},.count=1};
    return true;
}
static const char *fault;
static char launched[256];
static unsigned launches, recoveries;
static uint64_t guest = TITLE, expected_language;
static bool capture_audit, reject_after_audit;
static uint64_t armGetSystemTick(void) { return 100; }
static uint64_t randomGet64(void) { return 7; }
int __real_lstat(const char *, struct stat *);
int __wrap_lstat(const char *path, struct stat *st) {
    if (fault && !strcmp(path, fault)) { errno = EIO; return -1; }
    return __real_lstat(path, st);
}
void lfs_support(LfsSupport *out) { *out = (LfsSupport){.answered=1,.protocol=14,.usable=1}; }
int lfs_put_back(char *msg, size_t room) { (void)msg; (void)room; ++recoveries; return 0; }
bool iz_home_recover_game(const char *data, uint64_t title, char *error, size_t room) {
    assert(*data && title == guest);
    (void)error; (void)room; return true;
}
int lfs_preview(const LfsGame *game, LfsPreview *preview) {
    if (!*game->saves && game->chosen != game->title) {
        *preview = (LfsPreview){.choose_again=1,.why="The donor could not be selected."};
        return -1;
    }
    const bool own = game->chosen == game->title;
    *preview = (LfsPreview){.donor=game->chosen,.self=own,.sdsaves=game->sdsaves && !own};
    return 0;
}
'''
code += section(flow, "static bool sd_slot_valid(", "static int sd_free_slot(")
code += section(session, "static bool ready_folder(", "static void log_step(")
code += section(session, "bool iz_layered_game_data(", "static void read_folder(")
code += section(session, "static void find_launch_slots(", "bool iz_layered_import_stage(")
code += section(session, "static uint64_t guest_language(", "static bool read_native_control(")
code += section(session, "int iz_layered_start(", "const char *iz_layered_kind(")
code += r'''
int lfs_launch(const LfsGame *game, LfsPreview *preview, char *message, size_t room) {
    if (game->addons) {
        assert(game->title==TITLE && game->addons->count==1 && game->addons->ids[0]==1);
        assert(!strcmp(game->addons->path,"/fixture/dlc/aoc"));
    }
    assert(!game->prefer_running);  // the actual request must match the preview
    assert(game->chosen == preview->donor && game->recovery_nonce == 7);
    assert(game->title == guest && game->language == expected_language);
    assert(!!game->require_language == !!expected_language && !!game->require_user == (guest != TITLE));
    assert(!preview->pinned_launch_nonce);
    if (preview->sdsaves) assert(sd_slot_valid(game));
    if (capture_audit) {
        assert(preview->sdsaves);
        if (!iz_donor_save_audit_before(game->saves, game->chosen, game->attempt, message, room)) return -1;
        if (reject_after_audit) {
            snprintf(message, room, "Preparation failed after the donor audit.");
            return -1;
        }
    }
    const char *path = preview->self ? game->self_saves : game->saves;
    snprintf(launched, sizeof launched, "%s", path ? path : "");
    (void)message; (void)room; ++launches; return 0;
}

static void check(IzLayeredSession *l, const char *app, const char *path, uint64_t bytes, const char *profile) {
    IzLibraryEntry game = {.title_id=TITLE,.switch1=true};
    IzGameCardDetails card;
    assert(iz_layered_settings_write(l->data, &l->settings));
    iz_layered_preview(l);
    assert(l->preview_ready);
    iz_game_card_read(app, &game, true, 0, NULL, &card);
    const unsigned slot = l->preview.self ? l->settings.self_slot : iz_layered_effective_slot(l);
    IzSpaceAmount estimate = iz_space_slot_files(l->data, slot);
    unsigned before = launches;
    l->preview.pinned_launch_nonce = 6;
    if (path) {
        assert(!l->save_folder_unavailable && !*l->preview.why);
        assert(!strcmp(card.slot_path, path) && strstr(card.accounts, profile));
        assert(estimate.kind == IZ_SPACE_ESTIMATE && estimate.bytes == bytes);
        assert(!iz_layered_start(l, app, NULL, NULL));
        assert(launches == before + 1 && !strcmp(launched, path));
    } else {
        assert(l->save_folder_unavailable && strstr(l->preview.why, "Check the slot on microSD"));
        assert(!*card.slot_path && (strstr(card.accounts,"unavailable") || strstr(card.route,"unavailable")));
        assert(estimate.kind == IZ_SPACE_UNKNOWN && !iz_layered_check_save_folder(l));
        assert(iz_layered_start(l, app, NULL, NULL) == -1 && launches == before);
        assert(!l->preview.pinned_launch_nonce);
        assert(strstr(l->message, "Check the slot on microSD"));
    }
    assert(recoveries > before);
}

static void check_launch_retry(IzLayeredSession *l, const char *app, const char *slot) {
    char first[512];
    capture_audit = reject_after_audit = true;
    const unsigned before = launches;
    assert(iz_layered_start(l, app, NULL, NULL) == -1 && launches == before);
    assert(strstr(l->message, "failed after the donor audit"));
    const uint64_t previous = l->attempt;
    snprintf(first, sizeof first, "%s/.brerun-donor-%016llx-before.tsv", slot, (unsigned long long)previous);
    assert(!access(first, F_OK));

    reject_after_audit = false;
    const int result = iz_layered_start(l, app, NULL, NULL);
    if (result) fprintf(stderr, "Retry failed: %s\n", l->message);
    assert(!result && l->attempt != previous && launches == before + 1);
    assert(!strcmp(launched, slot) && !access(first, F_OK));
    capture_audit = false;
}

static void check_guest(const char *app) {
    guest = IZ_OCARINA_TITLE_ID;
    const uint64_t donor = UINT64_C(0x0400ddb020648000);
    IzLayeredSession l = {.settings={.slot=1,.mode=IZ_DONOR_TITLE,.donor=donor,.method=IZ_LAYERED_ENABLED,
                                    .standin=IZ_STANDIN_ON,.sdsaves=true},
                          .support={.usable=1,.protocol=14},.id=guest,.folder="prepared",
                          .prepared_switch2=true,.metadata.kind=2};
    IzLibrarySettings global = iz_load_library_settings();
    global.language = IZ_LANGUAGE_RUSSIAN;
    strcpy(global.pc_address,"192.168.123.123:65535");
    assert(iz_save_library_settings(&global));
    assert(!strcmp(iz_load_library_settings().pc_address,global.pc_address));
    strcpy(global.pc_address,"bad address");
    assert(!iz_save_library_settings(&global));
    global.pc_address[0]=0;
    assert(iz_save_library_settings(&global));
    assert(!iz_load_library_settings().pc_address[0]);
    IzGameSettings settings = iz_default_game_settings(donor, false);
    settings.language = IZ_LANGUAGE_JAPANESE;
    assert(iz_save_game_settings(app, donor, false, &settings));
    settings = iz_default_game_settings(guest, false);
    settings.language = IZ_LANGUAGE_DEFAULT;
    assert(iz_save_game_settings(app, guest, false, &settings));
    data_path(&l, app);
    assert(iz_layered_prefer_running(&l));
    l.settings.pinned_donor = true;
    assert(!iz_layered_prefer_running(&l));
    l.settings.pinned_donor = false;
    l.settings.donor = guest;
    assert(!iz_layered_prefer_running(&l));
    l.settings.donor = donor;
    iz_layered_preview(&l);
    assert(l.preview.donor == donor);
    for (unsigned i = 0; i < 2; ++i) {
        global.language = i ? IZ_LANGUAGE_ENGLISH_US : IZ_LANGUAGE_RUSSIAN;
        assert(iz_save_library_settings(&global));
        expected_language = iz_game_language_code(global.language);
        assert(expected_language && !iz_layered_start(&l, app, NULL, NULL));
    }
    assert(!mkdir("prepared",0777) || errno==EEXIST);
    FILE *control=fopen("prepared/control.nacp","wb");
    unsigned char raw[0x4000]={0};
    raw[0x302c]=1;
    assert(control && fwrite(raw,1,sizeof raw,control)==sizeof raw && !fclose(control));
    settings.language=IZ_LANGUAGE_RUSSIAN;
    assert(iz_save_game_settings(app,guest,false,&settings));
    expected_language=iz_game_language_code(IZ_LANGUAGE_ENGLISH_US);
    assert(!iz_layered_start(&l,app,NULL,NULL));
    assert(iz_game_language(app,guest)==IZ_LANGUAGE_RUSSIAN);
    assert(!guest_language("prepared", IZ_LANGUAGE_SYSTEM));
    assert(!unlink("prepared/control.nacp"));
    for (int lang = IZ_LANGUAGE_SYSTEM; lang < IZ_LANGUAGE_DEFAULT; ++lang) {
        settings.language = lang;
        assert(iz_save_game_settings(app, guest, false, &settings));
        expected_language = iz_game_language_code(lang);
        assert(!!expected_language == (lang != IZ_LANGUAGE_SYSTEM));
        assert(iz_game_language_code(iz_game_language(app, guest)) == expected_language);
        assert(!iz_layered_start(&l, app, NULL, NULL));
        assert(iz_game_language(app, donor) == IZ_LANGUAGE_JAPANESE);
    }
    assert(iz_game_direct_slot(app, guest) == 1);
    assert(iz_layered_initial_slot(app, TITLE, l.data, 1, 0) == 1);
    assert(iz_layered_initial_slot(app, guest, l.data, 1, 0) == 2);
    assert(iz_layered_initial_slot(app, guest, l.data, 1, 2) == 3);
    assert(iz_layered_initial_slot(app, guest, l.data, 7, 0) == 7);
    char saves[512], first[512], second[512], child[640], audit[640];
    snprintf(saves,sizeof saves,"%s/saves",l.data);
    assert(!mkdir(saves,0777) || errno == EEXIST);
    assert(iz_game_slot_path(l.data,1,first,sizeof first));
    assert(iz_game_slot_path(l.data,2,second,sizeof second));
    assert(!mkdir(first,0777) || errno == EEXIST);
    snprintf(child,sizeof child,"%s/0123456789abcdef0123456789abcdef",first);
    assert(!mkdir(child,0777));
    snprintf(audit,sizeof audit,"%s/.brerun-donor-0000000000000001-before.tsv",first);
    FILE *f = fopen(audit,"wb"); assert(f && !fclose(f));
    snprintf(child,sizeof child,"%s/backups",l.data);
    assert(!mkdir(child,0777) || errno == EEXIST);
    assert(iz_game_slot_backups(first,child,sizeof child));
    assert(!mkdir(child,0777));
    assert(iz_layered_initial_slot(app,guest,l.data,1,0) == 2);
    strcat(child,"/return-test");
    assert(!mkdir(child,0777));
    assert(iz_layered_initial_slot(app,guest,l.data,1,0) == 1);
    assert(!rmdir(child));
    assert(iz_layered_initial_slot(app,guest,l.data,1,0) == 2);
    fault = first;
    assert(iz_layered_initial_slot(app,guest,l.data,1,0) == 1);
    fault = NULL;
    snprintf(child,sizeof child,"%s/device",first);
    assert(!mkdir(child,0777));
    snprintf(child,sizeof child,"%s/device/device_save_data.sav",first);
    f = fopen(child,"wb"); assert(f && fputs("progress",f) >= 0 && !fclose(f));
    assert(iz_layered_initial_slot(app,guest,l.data,1,0) == 1);
    assert(!unlink(child));
    l.automatic_slot_from = 1;
    l.settings.slot = 2;
    l.settings.pinned_donor = true;
    iz_layered_preview(&l);
    const unsigned before = launches;
    assert(!mkdir(second,0777));
    assert(iz_layered_initial_slot(app,guest,l.data,1,0) == 3);
    assert(iz_layered_start(&l,app,NULL,NULL) < 0 && launches == before);
    assert(!rmdir(second));
    iz_layered_preview(&l);
    assert(!iz_layered_start(&l,app,NULL,NULL) && launches == before+1);
    assert(!strcmp(launched,second) && !access(audit,F_OK) && iz_game_direct_slot(app,guest) == 1);
    IzLayeredSettings stored;
    assert(iz_layered_settings_load(l.data,&stored) == IZ_CONFIG_READY);
    assert(stored.slot_selected && stored.slot == 2 && stored.pinned_donor && stored.donor == donor);
    l.metadata.kind = 3;
    assert(iz_layered_switch2_session(&l));
    l.prepared_switch1 = true;
    assert(!iz_layered_switch2_session(&l));
    l.prepared_switch1 = false;
    l.nsz = true;
    assert(!iz_layered_switch2_session(&l));
}

int main(int argc, char **argv) {
    assert(argc == 3);
    const char *app = argv[1], *data = argv[2];
    IzLayeredSession l = {.settings={.slot=7,.mode=IZ_DONOR_TITLE,.donor=DONOR,.method=IZ_LAYERED_ENABLED,
                                    .standin=IZ_STANDIN_ON,.sdsaves=true},
                          .support={.usable=1,.protocol=14},.nsz=true,.id=TITLE,.folder="prepared",
                          .attempt=armGetSystemTick()};
    data_path(&l, app);
    assert(!strcmp(l.data, data) && l.profile_slot == 1);
    char alias[512], numbered[512], other[512];
    snprintf(alias, sizeof alias, "%s/saves/slot-1", l.data);
    snprintf(numbered, sizeof numbered, "%s/saves/slot-2", l.data);
    snprintf(other, sizeof other, "%s/saves/slot-9", l.data);
    check(&l, app, alias, 11, "aaaaaaaa");
    check(&l, app, alias, 11, "bbbbbbbb");
    check_launch_retry(&l, app, alias);
    assert(access(numbered, F_OK) && errno == ENOENT);

    fault = alias;
    check(&l, app, NULL, 0, NULL);
    fault = NULL;

    l.profile_slot = 2;
    char selection[512]; snprintf(selection,sizeof selection,"%s/profiles/selection.txt",l.data);
    FILE *binding=fopen(selection,"wb"); assert(binding && fputs("/slot=2\n",binding)>=0 && !fclose(binding));
    FILE *invalid = fopen(numbered, "wb");
    assert(invalid && !fclose(invalid));
    check(&l, app, NULL, 0, NULL);
    assert(!unlink(numbered) && !symlink("slot-1", numbered));
    check(&l, app, NULL, 0, NULL);
    assert(!unlink(numbered) && !mkdir(numbered, 0700));
    check(&l, app, numbered, 0, "No SD profiles");
    assert(!rmdir(numbered));

    l.profile_slot = 1;
    binding=fopen(selection,"wb"); assert(binding && fputs("/slot=1\n",binding)>=0 && !fclose(binding));
    l.settings.donor = TITLE;
    l.settings.self = true;
    l.settings.self_slot = 1;
    check(&l, app, alias, 11, "aaaaaaaa");
    l.settings.donor = DONOR;
    l.settings.self = false;
    l.profile_slot = 9;
    char mod_config[512];
    snprintf(mod_config, sizeof mod_config, "%s/profiles/selection.txt", l.data);
    FILE *config = fopen(mod_config, "wb");
    assert(config && fputs("/slot=9\n",config) >= 0 && !fclose(config));
    check(&l, app, other, 0, "No SD profiles");
    assert(access(other, F_OK) && errno == ENOENT);
    check_guest(app);
    return 0;
}
'''

with tempfile.TemporaryDirectory(prefix="brerun-slot1-") as directory:
    temp = Path(directory)
    src, exe = temp / "route.c", temp / "route"
    src.write_text(code)
    flags = ["-Isrc", "-Wall", "-Wextra", "-Werror", "-ffunction-sections", "-fdata-sections"]
    objects = []
    for path in ("src/layered/bridge.cpp", "src/layered/modsets.cpp"):
        obj = temp / (Path(path).stem + ".o")
        subprocess.run(["c++", "-std=c++20", *flags, "-Wno-missing-field-initializers", "-c", path, "-o", obj], cwd=repo, check=True)
        objects.append(obj)
    audit_host = temp / "audit_host.o"
    subprocess.run(["cc", "-std=gnu17", *flags, "-Wno-deprecated-declarations", "-Dmain=main_audit_fixture",
                    "-c", "tests/save_audit_host.c", "-o", audit_host], cwd=repo, check=True)
    subprocess.run(["cc", "-std=gnu17", "-DIZ_HAS_SWITCH1", *flags, src, "src/settings.c", "src/nup.c",
                    "src/game_card.c", "src/save_history.c", "src/save_backup.c",
                    "src/layered/save_slot.c", "src/layered/preparation_space.c",
                    "-Itests/save_audit_host", "-Wno-deprecated-declarations", "src/layered/save_audit.c", audit_host,
                    *objects, "-lstdc++", "-lcrypto", "-lzstd", "-Wl,--gc-sections,--wrap=lstat,--wrap=fsync,--wrap=rename", "-o", exe], cwd=repo, check=True)
    roots = ("switch/nx2-brerun", "iz2s/modules/nx2-brerun")
    for layout, root in enumerate(roots):
        name = "launcher.nro" if layout else "nx2-brerun.nro"
        entries = (f"sdmc:/{root}/{name}", name, f"/{root}/{name}", f"{root}/{name}", "")
        for variant, entry in enumerate(entries):
            card = temp / f"{layout}-{variant}"
            # The canonical fixture has two saved copies. Alternate-install fixtures
            # put the only live slot across the marker's preferred layout.
            live = roots[1-layout] if variant else root
            other = root if variant else roots[1-layout]
            data = Path("sdmc:") / live / "contents/0100000000001000"
            fallback = Path("sdmc:") / other / "contents/0100000000001000"
            def put(path, content):
                path = card / path
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(content)
            saves = {data / "saves/slot-1" / ("a"*32) / "file": b"first",
                     data / "saves/slot-1" / ("b"*32) / "file": b"second"}
            if not variant:
                saves[fallback / "saves/slot-1" / ("c"*32) / "file"] = b"earlier root"
            else:
                put(fallback / "layered-log.txt", b"diagnostics without a save")
            for path, contents in saves.items():
                put(path, contents)
            before = {path: ((card/path).stat().st_ino, (card/path).stat().st_mtime_ns) for path in saves}
            put(data / "profiles/selection.txt", b"/slot=1\n")
            if layout:
                put(Path("sdmc:/iz2s/iz2sciv-sd-manifest.json"), b'{"format":"iz2sciv.sd.v1"}')
            subprocess.run([exe, entry, data], cwd=card, check=True)
            for path, contents in saves.items():
                assert (card/path).read_bytes() == contents
                assert ((card/path).stat().st_ino, (card/path).stat().st_mtime_ns) == before[path]
            assert (card/data/"saves/slot-1").exists()
            assert (card/fallback/"saves/slot-1").exists() == (variant == 0)
print("Both SD layouts passed entry path variants, canonical slot choice, unchanged profiles and launch retry after an immutable donor audit.")
print("Switch 2 system, global and per-game languages match Direct, with user selection independent of the donor.")
