"""Build the pinned MIT game runtime and prepare the GPL menu compatibility helper."""
from pathlib import Path
import hashlib
import json
import os
import subprocess
import sys
import tarfile

root = Path(__file__).resolve().parents[1]
out, version = Path(sys.argv[1]), sys.argv[2]
# Pinned upstream archive names and checksums are dependency metadata.
sources = json.loads((root / "tools/runtime-sources.json").read_text())
upstream = sources["upstream"]

def pinned_archive(component):
    entry = sources[component]
    archive = entry["archive"]
    variable = f"NXBR_{component.upper()}_SOURCE"
    path = Path(os.environ.get(variable, Path.home()/".cache/nx2-brerun"/(archive+".tar.gz")))
    if not path.is_file() or hashlib.sha256(path.read_bytes()).hexdigest() != entry["sha256"]:
        sys.exit(f"Set {variable} to the pinned {component} archive (docs/switch1-direct.md).")
    return path, archive

source, package = pinned_archive("game")
with tarfile.open(source) as tar:
    prefixes = tuple(package + "/" + sub for sub in ("loader/", "menu/source/usb/", "menu/source/compat_"))
    tar.extractall(out, members=(m for m in tar if m.name.startswith(prefixes)), filter="data")
(out/package).rename(out/"direct")
engine = out/"direct/loader"
runtime = engine/"runtime"

# Use only the graphics/pacing component from the newer MIT runtime.
graphics, package = pinned_archive("graphics")
with tarfile.open(graphics) as tar:
    for name in ("game.c", "keep.c", "nvnwatch.c", "nvnres.h", "nvnforce.h", "pace.h"):
        with tar.extractfile(package+"/loader/runtime/"+name) as stream:
            (runtime/name).write_bytes(stream.read())

def change(path, old, new, end=None):
    text = path.read_text()
    if text.count(old) != 1:
        raise ValueError(f"{path.name}: unexpected upstream layout at {old!r}")
    if end:
        begin = text.index(old)
        old = text[begin:text.index(end,begin)]
    path.write_text(text.replace(old,new))

from direct_usb import configure_usb
configure_usb(engine.parent/"menu/source/usb", change)

from direct_render import configure_render
watch = runtime/"nvnwatch.c"
configure_render(runtime,change)
(runtime/"direct_render.h").write_bytes((root/"src/direct_render.h").read_bytes())

# Reuse v0.8.0's on-device setup. The BreRun worker owns the operation and
# publishes the whole set, so there is no second thread or shared log.
compat = engine.parent/"menu/source"
extract = compat/"compat_extract.cpp"
change(extract, f'constexpr const char* kFolder = "sdmc:/{upstream}/compat";', 'const char *kFolder = nullptr;')
change(extract, 'constexpr int kLevel = 9;', 'constexpr int kLevel = 3;')
change(extract, f'    mkdir("sdmc:/{upstream}", 0777);\n    mkdir(kFolder, 0777);\n', '')
change(extract, '    if (ok) { // (which game they came from, and their build ids)', '',
       '    std::lock_guard lock{g_mutex};')
change(extract, 'std::thread g_thread;', '')
change(extract, '    g_thread = std::thread{Run};', '    Run();')
change(extract, '    if (g_thread.joinable()) {', '', '    g_state = {};')
change(extract, '        char path[96];', '        char path[192];')
# Allow for a complete Zstandard block before inspecting the NSO header.
change(compat/"compat_core.c", '    u8 in[64 << 10];', '    u8 in[144 << 10];')
with extract.open("a") as cpp:
    cpp.write("""
extern "C" int br_install_modules(const char *folder) {
    std::string error;
    CompatExtract::kFolder = folder;
    const bool started = CompatExtract::Start(error);
    CompatExtract::kFolder = nullptr;
    if (!started) return 1;
    const auto state = CompatExtract::Look();
    return state.finished && state.error.empty() ? 0 : 2;
}
""")

# Use the original build driver in the disposable build tree. BreRun keeps
# the per-title layout and chooses the slot after verifying the actual ID.
builder = engine/"tools/build_loader.py"
change(builder, "VERSION = '0.2.0'", f"VERSION = '{version}'")
change(builder, f"'{upstream} game loader', '{upstream}'", "'BreRun Direct', 'IZMYSH'")
change(builder, "    objs = []", """    objs = []
    cflags += ['-ffile-prefix-map=' + ROOT + '=engine', '-ffile-prefix-map=' + build.DKP + '=devkitpro']
    if os.environ.get('BR_TEST') == '1': cflags.append('-DIZ_BRERUN_TEST_INSTALL')""")
(runtime/"br_settings.c").write_text('#include "' + str(root/"src/settings.c") + '"\n')
(runtime/"br_storage.c").write_text('#include "' + str(root/"src/switch1/direct_storage.c") + '"\n')
main = runtime/"main.c"
# The selector runs in BreRun. Use the selected local account exactly once.
change(main, '// Capture a valid host AccountUid',
       '#include "' + str(root/"src/switch1/direct_profile_runtime.inc") + '"\n\n',
       "// The host library's heap is the memory")
change(main, '    nx2_preselected_capture();', """    if (!br_capture_profile(argc, argv)) {
        nx2_log("[applet] Switch 1 Direct: selected profile unavailable; launch stopped\\n");
        nx2_remote_stop();
        nx2_log_end();
        heap_back();
        return 1;
    }""")
change(main, "    // (started with no file named,", '''    extern const char *br_menu;
    extern u64 br_expected;
    extern int br_updates,br_safe_once;
    extern const char *br_patch;
    extern int br_select_modules(const char *);
    for (int k = 2; k < argc; ++k) {
        if (!strncmp(argv[k],"modules=",8) && !br_select_modules(argv[k]+8)) return -1;
        if (!strcmp(argv[k], "updates=off")) br_updates = 0;
        if (!strcmp(argv[k], "safe=once")) br_safe_once = 1;
        if (!strncmp(argv[k],"patch=sdmc:/",12)) br_patch = argv[k]+6;
    }
    br_menu = menu;
    for (int k = 2; k < argc; ++k)
        if (!strncmp(argv[k], "title=", 6)) br_expected = strtoull(argv[k]+6, NULL, 16);
    const char *which = argc >= 2 && menu ? argv[1] : NULL;
''', '    const int opened = which')
change(main,f'{upstream} game loader %s','BreRun Direct %s')
change(main, f"no NUP file was named: this program is started by {upstream}'s menu",
       "No game selected. Start Direct from the BreRun library.")
change(main, '    if (menu && envHasNextLoad()) envSetNextLoad(menu, menu);',
       r'''    if (menu) {
        // Register BreRun before loading any code. Returning from main leaves
        // the launcher in control, even on a failed Direct startup.
        if (!envHasNextLoad() || R_FAILED(envSetNextLoad(menu, menu)))
            nx2_log("[direct] Return to BreRun unavailable; reopen it from the launcher\n");
    }''')
change(runtime/"nx2.h",f'#define NX2_TOOL "{upstream}"','#include "' + str(root/"src/install_layout.h") + '"\n#define NX2_TOOL "NX2 BreRun"')
change(runtime/"log.c",'    mkdir("sdmc:/" NX2_TOOL, 0777);','    // BreRun prepares the app directory.')
# Do not retry a truncated split path as an unrelated single file.
change(runtime/'nsp.c', '''    if (count < 1) count = 1, snprintf(found[0].path, sizeof found[0].path, "%s", path);''',
       '''    f->nparts = 0, f->size = 0;
    if (count < 1) {
        if (strlen(path) >= sizeof found[0].path) return -1;
        count = 1;
        strcpy(found[0].path, path);
    }''')
# Search siblings only when the complete parent directory fits.
change(runtime/"nsp.c", '''    snprintf(beside.dir, sizeof beside.dir, "%s", game_path);
    char *slash = strrchr(beside.dir, '/');''', '''    const char *slash = strrchr(game_path, '/');
    if (!slash || (size_t)(slash - game_path) >= sizeof beside.dir) return;
    memcpy(beside.dir, game_path, (size_t)(slash - game_path));
    beside.dir[slash - game_path] = 0;''')
change(runtime/"nsp.c", '''    if (!slash || !beside.names) return;
    *slash = 0;''', '    if (!beside.names) return;')
change(runtime/'patches.c', 'static int switch_files(',
       '#include "' + str(root / 'src/switch1/patch_storage.h') + '"\n\n',
       'void nx2_patches_step(')
change(runtime/"nsp.c", '#include <sys/stat.h>',
       '#include <sys/stat.h>\n#include "' + str(root/"src/switch1/direct_romfs.h") + '"')
change(runtime/"nsp.c", '    if (file_open(&files[0], p) || !files[0].size) {',
       '''    uint64_t expected = 0;
    bool directory;
    if (!remote && !br_direct_romfs(root, p, sizeof p, &expected, &directory)) {
        nx2_log("[folder] Missing or inconsistent RomFS parts in %s\\n", root);
        return -1;
    }
    if (file_open(&files[0], p) || !files[0].size || (expected && files[0].size != expected)) {
        file_close(&files[0]);''')
change(runtime/"nsp.c", "    if (!find_update(title, upath, sizeof upath, &u)) {",
       """    extern int br_updates;
    extern const char *br_patch;
    if (br_patch) {
        if (strlen(br_patch)>=sizeof upath) return -1;
        strcpy(upath,br_patch);
    }
    if (br_updates && (br_patch || !find_update(title, upath, sizeof upath, &u))) {""")
change(runtime/"nsp.c", "            !update.romfs.patch) {",
       """            !update.romfs.patch || (br_patch && (!update.has_meta ||
            update.title!=((title & ~0xFFFull) | 0x800) || update.version<=game.version))) {
            if (br_patch) return -1;""")
change(runtime/"nsp.c", "    find_addons(title);",
       '    extern u64 br_program_revision;\n    if (with_update ? update.has_meta : game.has_meta) br_program_revision=(u64)(with_update ? update.version : game.version)+1;\n    if (with_update || strncmp(path,"sdmc:/",6)) find_addons(title);')
change(runtime/"nsp.c", "            int have = 0;  // (the same one in two files: the first)",
       """            extern _Bool br_addon_enabled(u64, u64);
            if (!strncmp(path,"sdmc:/",6) && !br_addon_enabled(title, a->nca.title)) continue;
            int have = 0;""")
game = runtime/"game.c"
change(game, f"LayeredFS, in place of a title, from {upstream}'s menu",
       "LayeredFS from the BreRun library")
change(game,f'static char home[40] = "/{upstream}/unknown";','''static char home[72] = "/switch/" IZ_INSTALL_FOLDER "/.runtime";
extern FILE *br_open_direct_defaults(void);
extern _Bool br_storage(u64, char *, size_t, char *, size_t);
extern const char *br_direct_setting(const char *);
extern _Bool br_panel_required(void);''')
change(game,f'    strcpy(home, "/{upstream}/")','''    if (bits32 || !br_storage(title, home, sizeof home, save, sizeof save)) {
        nx2_log("[game] Check architecture, title and available BreRun Direct slots.\\n");
        return -1;
    }
    nx2_log("[save] Direct: sdmc:%s/%s\\n", home, save);
''','    if (aoc_pkg_count)')
change(game, '    {  // game.cfg\'s "save":', '', '    {  // game.cfg\'s "memory":')
# br_storage already resolved the game's loader.cfg and the active library.cfg.
# Do not overwrite that choice with the engine's private defaults.
change(game, '    // The language the game is told to use when it asks',
       r'''    extern int br_filter_game_language(u32);
    char br_preference[8];
    memcpy(br_preference, nx2_game_language, sizeof br_preference);
    if (br_filter_game_language(br_language_mask))
        nx2_log("[lang] Unsupported %s (NACP mask %x), using %s for this run\n",
                br_preference[0] ? br_preference : "system", (u64)br_language_mask, nx2_game_language);
    nx2_log("[lang] Switch 1 Direct: %s\n", nx2_game_language[0] ? nx2_game_language : "system");
''', '    for (u32 k = 0; k < aoc_pkg_count;)')
change(runtime/'gl2.c', 'void *nx2_override(const char *name) {',
       '#include "' + str(root/'src/switch1/direct_language.inc') + '"\n' +
       '''void *nx2_override(const char *name) {
    void *language = br_language_binding(name);
    if (language) return language;''')
change(runtime/'svc.c', 'the game asks its language (command 21): told \\"%s\\" (game.cfg)',
       'the game asks its language (command 21): told \\"%s\\" (BreRun)')
# Both Direct engines resolve the library's exact Title ID, Atmosphere
# preference and ordered local packs. No mutable mod state is copied.
change(game, 'static char modset[64];', '', '\n')
change(game, 'static int lay_card(Rom *r,', '#include "' + str(root/'src/switch1/direct_mods.inc') + '"\n\n',
       '// (the names in order, as the image')
change(game, '    setting("modset", modset, sizeof modset);', '''    BrAddonSources br_packs __attribute__((cleanup(br_drop_addons))) = {0};
    {
        char error[256] = "", said[8];
        setting("mods", said, sizeof said);
        nx2_mods_codes = 0;
        roms[0].replaced = roms[0].added = 0;
        BrModTree tree = {.rom = &roms[0], .sd = nup.sd, .addons = aoc_pkg_count ? &br_packs : NULL};
        if (!strcmp(said, "off")) nx2_log("[mods] disabled in game.cfg\\n");
        else if (br_mods(br_lay_mod, &tree, error, sizeof error) < 0) {
            br_drop_addons(&br_packs);
            nx2_log("[mods] Could not index RomFS sources: %s\\n", error);
            return -1;
        }
    }
''', '    if (rom_build(&roms[0])) {')
change(game, '"sdmc:%s/exefs_patches"', '"sdmc:%s/switch1-patches"')
change(game, f'            snprintf(path, sizeof path, "sdmc:/{upstream}/compat/%s.nso.zst", compat[j]);',
       '''            extern const char *br_selected_modules(void);
            const char *directory = br_selected_modules();
            if (!directory) return -1;
            snprintf(path, sizeof path, "%s/%s.nso.zst", directory, compat[j]);''')
change(game, f'FILE *m = fopen("sdmc:/{upstream}/menu.cfg", "r");', 'FILE *m = br_open_direct_defaults();')
change(game, 'from = "menu.cfg";', 'from = "direct-defaults.cfg";')
change(game,'            nx2_overlay_keys(keys, from);','''            extern const char *br_global_menu_keys;
            if (br_global_menu_keys && *br_global_menu_keys)
                nx2_overlay_keys(br_global_menu_keys, "library.cfg");
            else nx2_overlay_keys(keys, from);''')
game.write_text('#include <errno.h>\n'+game.read_text())
# No cross-title fallback into another launcher's save tree.
rom = runtime/"rom.c"
change(rom, f'#define NX2_HOME "/{upstream}/none"', '#define NX2_HOME "/switch/" IZ_INSTALL_FOLDER "/.runtime"')
change(rom, f'// Formats "/{upstream}/', '', '// Read-only IFileSystem commands')
change(rom, '            if (cmd == 53 && host_fs && (save_type == 1 || save_type == 3)) {',
       '            {\n', '                nx2_log("[save] the SDK asks for another title\'s save data %16x (command %u')
change(game, '        nx2_overlay = !strcmp(said, "on") ? 1 : !strcmp(said, "off") ? 0 : nx2_compat;',
       '        extern unsigned br_hud;\n        extern int br_menu_enabled,br_show_panel;\n        nx2_overlay = br_panel_required();')
change(game,'if (nx2_overlay) {  // (the buttons that open its menu:',
       'if (nx2_overlay && br_menu_enabled) {  // (the buttons that open its menu:')
change(game,'            nx2_log("[overlay] %s%s', r'''            nx2_log("[overlay] %s, in-game menu %s, performance HUD %s\n",
                    nx2_overlay?"ready":"NO MEMORY for it",nx2_overlay && br_menu_enabled?"on":"off",
                    nx2_overlay && br_show_panel?"on":"off");
''', '            if (nx2_overlay && nx2_compat) {  // (FSR')
change(game, 'static void setting(const char *key, char *to, u64 room) { setting_in(nx2_file("game.cfg"), key, to, room); }',
       """static void setting(const char *key, char *to, u64 room) {
    const char *choice = br_direct_setting(key);
    if (choice) snprintf(to,room,"%s",choice);
    else setting_in(nx2_file("game.cfg"),key,to,room);
}""")
change(game, '            setting("panelshown", said, sizeof said);', """            extern void nx2_hud_set_mode(int);
            nx2_panel = br_show_panel;
            if (br_hud && br_hud <= 4) nx2_hud_set_mode(br_hud == 4 ? 2 : br_hud == 3 ? 3 : br_hud - 1);
""", '            nx2_keep_start();')
change(runtime/'keep.c', '    if (write_changed(now)) {', '''    extern int br_overlay_tuning(const char *const *,const char (*)[32],const char (*)[32],unsigned);
    if (br_overlay_tuning(keys,kept,now,KEYS) || write_changed(now)) {''')
change(runtime/'keep.c', "game.cfg couldn't be written: what is changed here is for this run only",
       "Some overlay choices could not be saved. Check Direct performance on return")
# A stalled device must not keep the game's buffer after its caller returns.
# Stop the process on a deadline rather than freeing the in-flight destination.
remote = runtime/"remote.c"
# Keep PC game reads separate from the caller's audio, graphics and file buffers.
pc_read = 'static int net_read_once(int file, u64 at, u8 *to, u64 size) {'
change(remote, pc_read, '#include "' + str(root / 'src/switch1/pc_blocks.h') + '"\n' + pc_read)
change(remote, '    if (net_file != file && net_open(file)) return -1;',
       '''    if (net_file != file && net_open(file)) return -1;
    if ((!to && size) || at > rf[file].size || size > rf[file].size - at) return -1;''')
change(remote, 'r.size != n || recv_all(to, n)', 'r.size != n || br_receive_block(to, n)')
change(remote, '    wait_past(&jobs_done, was);', """    const u64 started = armGetSystemTick();
    while (__atomic_load_n(&jobs_done, __ATOMIC_SEQ_CST) == was) {
        svcWaitForAddress(&jobs_done, ArbitrationType_WaitIfEqual, was, 1000000000ll);
        if (armTicksToNs(armGetSystemTick() - started) >= 45000000000ull &&
            __atomic_load_n(&jobs_done, __ATOMIC_SEQ_CST) == was) {
            extern void nx2_crash(const char *);
            extern void nx2_exit(void) __attribute__((noreturn));
            nx2_crash("No response from the USB drive or PC for 45 seconds. Reconnect and reopen the game.");
            nx2_exit();
        }
    }
""", '    return job.rc;')
change(remote, '    rf[file].size = r.size, net_file = file;', """    if (rf[file].size && rf[file].size != r.size) {
        net_drop();
        return -1;
    }
    rf[file].size = r.size, net_file = file;""")
change(remote, '            if (job.rc) {  // (once more on a new connection:', '', '        }\n        reads++;')
change(remote, '    if (!worker_up) return -1;\n    nx2_spin_lock(&job_lock);\n    job.op = JOB_OPEN,',
       '    if (!worker_up || strlen(inner(path)) >= sizeof rf[0].path) return -1;\n    nx2_spin_lock(&job_lock);\n    job.op = JOB_OPEN,')
# A rejected graphics pool can precede the very first frame. Record the
# process budgets at the failure instead of waiting for the periodic FPS log.
graphics_report = '#include "' + str(root/'src/switch1/direct_graphics_report.h') + '"\n'
graphics_storage = '#include "' + str(root/'src/switch1/direct_graphics_storage.inc') + '"\n'
change(main, '    const int opened = which ? nx2_game_open(which) : -2;', '''    const int opened = which ? nx2_game_open(which) : -2;
    extern int nx2_compat;
    extern u64 br_prepare_graphics_storage(u64, int);
    u64 br_render_bytes = 0;''')
change(main, '        const u64 end = nx2_game_room_end(), host = end > heap_at ?',
       '''        br_render_bytes = br_prepare_graphics_storage(nx2_game_title_id, nx2_compat);
        const u64 end = nx2_game_room_end(), host = end > heap_at ?''')
change(main, 'const u64 aside = slack + nx2_compat_block + (512ull << 20);',
       'const u64 aside = slack + nx2_compat_block + ((512ull << 20) - br_render_bytes);')
change(runtime/'nvnwatch.c', 'static GetProc real_get;',
       'static GetProc real_get;\nstatic void *fps_device;\n' + graphics_report + graphics_storage)
change(runtime/'nvnwatch.c', 'static void *fps_device;\nstatic int ov_top_first;', 'static int ov_top_first;')
change(runtime/'nvnwatch.c', '    const u64 r = watched[k].real(a, b, c, d);',
       '''    const int pool_op = br_pools.storage && watched[k].kind == 3;
    const u64 r = pool_op && !strcmp(watched[k].name, "nvnMemoryPoolInitialize")
        ? br_init_pool(watched[k].real, a, b, c, d)
        : watched[k].real(a, b, c, d);
    if (watched[k].kind==3 && !strcmp(watched[k].name,"nvnMemoryPoolInitialize")) {
        extern void br_graphics_pool_result(int);
        br_graphics_pool_result((r & 0xff)!=0);
    }
    if (br_pools.storage && watched[k].shows) br_render_presented();
    if (pool_op && !strcmp(watched[k].name, "nvnMemoryPoolFinalize")) br_end_pool(a);''')
change(runtime/"nvnwatch.c", '    if (!(r & 0xFF) && strstr(watched[k].name, "Initialize"))',
       r"""    if (!(r & 0xFF) && !strcmp(watched[k].name,"nvnMemoryPoolInitialize")) {
        br_report_graphics_pool(real_get, fps_device, (const void *)b);
        static unsigned reports;
        if (__atomic_fetch_add(&reports,1,__ATOMIC_RELAXED)<3) {
            u64 total=0, used=0, gpu=0, gpu_used=0;
            if (R_SUCCEEDED(svcGetInfo(&total,InfoType_TotalMemorySize,CUR_PROCESS_HANDLE,0)) &&
                R_SUCCEEDED(svcGetInfo(&used,InfoType_UsedMemorySize,CUR_PROCESS_HANDLE,0)))
                nx2_log("[direct] pool failure, process memory used / limit (KiB): %u / %u\n", used>>10, total>>10);
            if (R_SUCCEEDED(svcGetInfo(&gpu,31,CUR_PROCESS_HANDLE,0)) &&
                R_SUCCEEDED(svcGetInfo(&gpu_used,32,CUR_PROCESS_HANDLE,0)))
                nx2_log("[direct] pool failure, graphics memory used / limit (KiB): %u / %u\n", gpu_used>>10, gpu>>10);
        }
    }
    if (!(r & 0xFF) && strstr(watched[k].name, "Initialize"))""")
# Keep the existing service calls and return values intact. Record both error
# domains when the existing compatibility request fails after the trace cap.
svc = runtime/'svc.c'
change(svc, '    u8 gpu_asked[0x20];', '    u8 gpu_asked[0x20];\n    u32 br_kernel[2] = {0}, br_service[2] = {0}, br_reply[2] = {0};')
change(svc, '            given = !rc2 && rd32(m) == 0x75 && !res;',
       '            br_kernel[way] = rc2;\n            br_service[way] = rc2 ? 0 : rd32(m + 8);\n'
       '            br_reply[way] = rc2 ? 0 : rd32(m);\n'
       '            given = !rc2 && rd32(m) == 0x75 && !res;')
change(svc, '        if (given) put32(m, 0x77);',
       '        if (!given) br_report_graphics_request(at, rd64(gpu_asked + 16), gpu_asked[0x18], br_kernel, br_service, br_reply);\n'
       '        if (given) put32(m, 0x77);')
svc.write_text(graphics_report + svc.read_text())
# The two quotas share a slot but grow independently. Only inspect the
# already selected game's bounded control record, including prepared games.
for header in ('device_quota.h', 'device_runtime.inc'):
    (runtime/header).write_bytes((root/'src'/header).read_bytes())
change(game,'s64 nx2_game_save_data_size, nx2_game_save_journal_size;',
       '#include "device_quota.h"\nBrDeviceQuota br_game_device;\nstatic u32 br_language_mask;\ns64 nx2_game_save_data_size, nx2_game_save_journal_size;')
change(game,'        nx2_game_save_data_size = 0, nx2_game_save_journal_size = 0;',
       '        br_language_mask = 0;\n        br_game_device = (BrDeviceQuota){0};\n        nx2_game_save_data_size = 0, nx2_game_save_journal_size = 0;')
change(game,'        if (kind == nacp_kind && size >= 0x3090) {',
       '''        if (kind == nacp_kind && size == 0x4000 && !br_language_mask)
            br_language_mask = r32(meta + at + 8 + 0x302c);
        if (kind == nacp_kind && size >= 0x30a0 && !br_game_device.data && !br_game_device.journal)
            br_game_device = br_device_sizes(meta + at + 8 + 0x3090, size - 0x3090);
        if (kind == nacp_kind && size >= 0x3090) {''')
change(runtime/'gl2.c','#include "nx2.h"', '''#include "nx2.h"
#include "device_quota.h"
extern BrDeviceQuota br_game_device;
#define BR_SLOT_QUOTA br_game_device
#define BR_SLOT_ACTIVE nx2_has_sd_save_fs
#include "device_runtime.inc"''')
change(runtime/'gl2.c','    static int native = -1;',
       '''    void *device_size = br_device_binding(name);
    if (device_size) return device_size;
    static int native = -1;''')

(runtime/'direct_keyboard.inc').write_bytes((root/'src/switch1/direct_keyboard.inc').read_bytes())
change(runtime/'gl2.c','void *nx2_override(const char *name) {','''#include "direct_keyboard.inc"
void *nx2_override(const char *name) {
    extern int nx2_compat;
    void *keyboard = br_keyboard_binding(name,nx2_compat);
    if (keyboard) return keyboard;''')
change(runtime/'log.c', '        const int due = !q &&', '''        extern void br_keyboard_tick(int);
        br_keyboard_tick(q || closing);
        const int due = !q &&''')

from direct_saves import add_slot_saves
add_slot_saves(runtime, True)

# Direct diagnostics live in the embedded engine. No game-specific IDs or
# extra media operations. Only observe resolved Switch 1 imports.
media = root/'src/switch1'
(runtime/'direct_media.c').write_text('#include "' + str(media/'direct_media.c') + '"\n')
(runtime/'direct_player.c').write_text('#include "' + str(media/'direct_player.c') + '"\n')
(runtime/'direct_media.h').write_text('#include "' + str(media/'direct_media.h') + '"\n')
for unit in ('nsp.c', 'loader.c', 'rom.c', 'gl2.c', 'log.c'):
    file = runtime/unit
    file.write_text('#include "direct_media.h"\n' + file.read_text())
for source, prefix in enumerate(('    nx2_log("[nsp] read in place:', '    nx2_log("[folder] %s read in place:')):
    change(runtime/'nsp.c', prefix,
           f'#ifndef NX2_NSP_PC\n    br_media_source({source}, files[0].nparts, np);\n#endif\n' + prefix)

loader = runtime/'loader.c'
from runtime_safety import remove_fault_test, protect_host_thumbnail, guard_exit_report
remove_fault_test(loader)
protect_host_thumbnail(runtime)
guard_exit_report(runtime)
# Older SDKs have no nn::init::Start. Their manual startup still enters
# nnosInitialize via the compatibility layer and needs the same SDK metadata.
change(loader, '    if (os_init) os_init(main_thread, NULL);',
       r"""    if (os_init) {
        void *args = NULL;
#ifdef NX2_LOADER
        args = (void *)compat_start_made();
#endif
        os_init(main_thread, args);
        nx2_log("[start] legacy nnosInitialize returned (compat settings: %s)\n", args ? "yes" : "no");
    }""")
# Attribute each legacy startup step to its actual provider. Keep the existing
# per-step log count so we do not introduce extra SD waits in the normal path.
change(loader, r'    nx2_log("[start] %s%s\n", name, f ? "" : ": not in this game");',
       r"""    const char *provider;
    u64 offset;
    if (f && nx2_where((u64)f, &provider, &offset))
        nx2_log("[start] %s (%s+%x)\n", name, provider, offset);
    else
        nx2_log("[start] %s%s\n", name, f ? "" : ": not in this game");""")
change(loader, '                if (mine) v = mine, overridden++;\n            } else if (!strncmp(name, "_ZN5movie",',
       """                if (mine) v = mine, overridden++;
                extern int nx2_compat;
                if (nx2_compat && type == R_JUMP_SLOT && v)
                    v = br_media_audio(name, v, mine != NULL);
            } else if (!strncmp(name, "_ZN5movie",""")
# Some movie calls are defined in the same module. Use the existing first-call
# trace's final target for both imported and local calls, leaving SDK slots alone.
change(loader, '    plt[plt_count].target = target, plt[plt_count].name = name, plt[plt_count].slot = slot;',
       """    extern int nx2_compat;
    if (nx2_compat) target = br_player_binding(name, target);
    plt[plt_count].target = target, plt[plt_count].name = name, plt[plt_count].slot = slot;""")
change(loader, '        nx2_log("[call] %s, from %s+%x',
       '        br_media_first_call(plt[i].name);\n        nx2_log("[call] %s, from %s+%x')
for marker, event in (('nx2_log("[movie] the game sets a video decoder', 'CONFIG'),
                      ('mv_say("started",', 'START'),
                      ('mv_say("input sent:', 'INPUT'),
                      ('mv_say("a picture given:', 'FRAME')):
    change(runtime/'gl2.c', '    '+marker,
           f'    br_media_movie(BR_PLACEHOLDER_{event});\n    '+marker)
change(runtime/'gl2.c', '    if (to && size) memcpy(to, mv_out, size);',
       '    if (to && size) { memcpy(to, mv_out, size); br_media_movie(BR_PLACEHOLDER_COPY); }')
change(runtime/'gl2.c', '    if (to) memcpy(to, mv_out, mv_size());',
       '    if (to) { memcpy(to, mv_out, mv_size()); if (mv_size()) br_media_movie(BR_PLACEHOLDER_COPY); }')
change(rom, '        if (size > buf_size || offset > whole', """        br_media_read_begin();
        if (size > buf_size || offset > whole""")
change(rom, '        __atomic_add_fetch(&nx2_rom_ticks, armGetSystemTick() - t0, __ATOMIC_RELAXED);',
       """        const u64 elapsed = armGetSystemTick() - t0;
        br_media_read_end(size, got, rc, armTicksToNs(elapsed) / 1000000);
        __atomic_add_fetch(&nx2_rom_ticks, elapsed, __ATOMIC_RELAXED);""")
# The regular nx2_log can wait for its own writer. Enqueue a complete sample
# directly on that thread before the existing flush, including on clean exit.
change(runtime/'log.c', 'static void writer_main(void *arg) {',
       f'#define BR_CLASSIC_METER\n#include "{media}/direct_graphics_stats.inc"\nstatic void writer_main(void *arg) {{')
from direct_return import install_return_cleanup
install_return_cleanup(runtime, change)
change(runtime/'log.c', '        if (due) looked = tick, mode_said();',
       """        br_graphics_poll(tick,q || (closing && !closed_said) || crash_now,
                         crash_now || (q && crash_why && !closing));
        if (due) looked = tick, mode_said();
        extern int iz_overlay_flush(void);
        if (!crash_now && (due || q || closing)) iz_overlay_flush();
        if (due || q || (closing && !closed_said) || crash_now) {
            static char sample[3072];
            const u32 frames = __atomic_load_n(&nx2_shown, __ATOMIC_RELAXED);
            const int last = q || closing || crash_now;
            size_t count = br_media_sample(sample, sizeof sample, armTicksToNs(tick) / 1000000, frames, last);
            count += br_player_sample(sample + count, sizeof sample - count, frames, last);
            if (count) {
                const u64 at = __atomic_fetch_add(&ring_in, (u64)count, __ATOMIC_SEQ_CST);
                for (size_t k = 0; k < count; ++k) ring[(at + k) & (RING - 1)] = sample[k];
            }
        }""")
from direct_overlay_theme import style_overlay
for header in ('direct_session.h','direct_session_panel.h','direct_workers.h'):
    (runtime/header).write_bytes((media/header).read_bytes())
style_overlay(watch, change)
from direct_lifetime import install_worker_shutdown, install_audio_cleanup
install_worker_shutdown(runtime, change)
install_audio_cleanup(runtime, change)
for header in ('overlay_surface.h','overlay_shortcut.h','overlay_design.h'):
    (runtime/header).write_bytes((root/'src'/header).read_bytes())
# Eight pages for native (packed) capture, blend and display at 1080p.
# The static layout checks in nvnwatch.c also cover the aligned tail of each page.
change(runtime/'nx2.h', '#define NX2_OVERLAY_POOL 0xD29000', '#define NX2_OVERLAY_POOL 0xFA9000')

# An explicitly solid HUD must survive a relaunch with the new 75% default.
change(game, 'if (!strcmp(rate, "75") ||', 'if (!strcmp(rate, "100")) nx2_hud_alpha=100;\n                else if (!strcmp(rate, "75") ||')
change(runtime/'keep.c', 'if (nx2_hud_alpha < 100) snprintf(v[OPACITY]', 'snprintf(v[OPACITY]')
from direct_movie import stage_movie
stage_movie(runtime, builder, media, change)
from direct_presentation import stage_adaptive, stage_display_profiles
stage_adaptive(runtime,media,change)
stage_display_profiles(runtime,change)
change(game,'    if (!strcmp(name, "main")) br_movie_build(bid_hex);',
       '''    if (!strcmp(name, "main")) {
        extern void br_graphics_main_id(const char *);
        br_movie_build(bid_hex);
        br_graphics_main_id(bid_hex);
        extern unsigned br_auto_graphics(const char *,u64);
        u64 host_limit=0;
        if (R_SUCCEEDED(svcGetInfo(&host_limit,31,CUR_PROCESS_HANDLE,0))) {
            const unsigned failed_kib=br_auto_graphics(bid_hex,host_limit);
            if (failed_kib) {
                extern int nx2_mode_forced;
                nx2_mode_forced=1;
                nx2_log("[graphics] Auto: handheld for this run. Last graphics pressure at %u KiB, host limit %u KiB.\\n",
                        (u64)failed_kib,host_limit>>10);
            }
        }
    }''')
from direct_ips import attach_ips
attach_ips(root,runtime,builder,change)
from runtime_safety import add_startup_detail
add_startup_detail(runtime)
from direct_mod_paths import check_mod_paths
check_mod_paths(runtime)
from direct_addons import configure_direct_addons
configure_direct_addons(runtime, change)
from direct_compat import configure_direct_compat
configure_direct_compat(runtime,change)
from direct_fault import install_fault_retry
install_fault_retry(runtime,media,change)
subprocess.run([sys.executable,builder,'--out',out],check=True)
nro = (out/'nx2-game.nro').read_bytes()
assert nro[16:20] == b'NRO0' and len(nro)<8*1024*1024
digest = hashlib.sha256(nro).hexdigest()
(out/'direct_engine_digest.h').write_text('#define BR_ENGINE_SHA "'+digest+'"\n')
print(f"BreRun Direct {version}: {len(nro)} bytes, SHA-256 {digest}")
