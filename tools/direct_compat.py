"""Compatibility updates for the pinned Switch 1 Direct runtime."""
from pathlib import Path


def configure_direct_compat(runtime, change):
    loader = runtime / 'loader.c'
    change(loader, 'static u64 lookup(const char *name) {\n    void *v = nx2_symbol(name);',
           '''static u64 lookup(const char *name) {
    // Late modules use the same filesystem and settings as startup modules.
    void *v = nx2_override(name);
    if (!v) v = nx2_symbol(name);''')
    before = '    for (unsigned k = 0; k < nx2_module_count && compat_settings.count < 11; k++) {'
    change(loader, before, '''    memset(&compat_start, 0, sizeof compat_start);
    memset(&compat_settings, 0, sizeof compat_settings);
''' + before)
    change(loader, '    nx2_log("[compat] the start is handed',
           r'''    static const char executable[] = "main";
    memcpy(compat_start.arguments_and_argv, executable, sizeof executable);
    compat_start.arguments = sizeof executable - 1;
    // Restore the Switch 1 SDK's four-frame decoder queue.
    compat_settings.movie = 1ull << 13;
    nx2_log("[compat] argv=main SDK ranges=%u movie=%x\n",
            (u64)compat_settings.count, compat_settings.movie);
''', '    return (u64)&compat_start;')
    change(loader, "the program's arguments (none here)", "the program's arguments")
    # The wrapper has no dynamic entries, BSS or unwind table of its own.
    change(runtime / 'merge.c', '    w[14] = (u32)PAGE;', '''    w[14] = (u32)PAGE;
    const u32 header[] = {0x30444f4d, 0x40, 0x60, 0x60, 0x60, 0x60, 0x60};
    w[1] = 0x100;
    memcpy(merged.image + w[1], header, sizeof header);
    memset(merged.image + w[1] + header[1], 0, 2 * sizeof(u64));''')
    profile = Path(__file__).resolve().parents[1] / "src/switch1/direct_performance.inc"
    (runtime / profile.name).write_bytes(profile.read_bytes())
    override = 'void *nx2_override(const char *name) {'
    change(runtime / "gl2.c", override, '#include "direct_performance.inc"\n' + override + '''
    extern int nx2_compat;
    if (nx2_compat) {
        void *profile = br_profile_binding(name);
        if (profile) return profile;
    }''')
    change(runtime / 'hhboost.c', 'at == DOCKED_SPEEDS ? 0x20003 : at',
           'at == DOCKED_SPEEDS ? 0x30000 : at')
    # The ring is for trace history, not rendering or video frames.
    change(runtime / 'nx2.h', 'NX2_NVN_RING = 65536', 'NX2_NVN_RING = 4096')
    change(runtime / 'game.c', '#define PIECES 512', '#define PIECES 2048')
    change(runtime / 'game.c', '#define NX2_AOC_MAX 64', '#define NX2_AOC_MAX 128')
    change(runtime / 'rom.c', '#define ROM_IMAGES 65', '#define ROM_IMAGES 129')
    change(runtime / 'nup_toc.h', 'packages > 64', 'packages > 256')
