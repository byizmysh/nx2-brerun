"""Adapt a build-only copy of nx2-relink 0.1.12 to select its game at runtime."""
from pathlib import Path
import shutil
import sys
from tools.runtime_safety import remove_fault_test, protect_host_thumbnail, guard_exit_report

upstream, output = map(Path, sys.argv[1:])
shutil.copytree(upstream / "runtime", output)
for file in (Path(__file__).resolve().parent / "src/runtime-upstream").iterdir():
    shutil.copyfile(file, output / file.name)
remove_fault_test(output / "loader.c")
protect_host_thumbnail(output)
guard_exit_report(output)


def replace(name, old, new):
    path = output / name
    source = path.read_text()
    if source.count(old) != 1:
        raise ValueError(f"{name} no longer matches nx2-relink 0.1.12: {old}")
    path.write_text(source.replace(old, new))


replace("gl2.c", '#define HOST_MAX 1024', '#include "direct_capacity.inc"\n#define HOST_MAX 1024')
replace("gl2.c", '        void *watch = nx2_nvn_watch(name);',
        '        extern void *br_hud_controller(const char *);\n'
        '        void *controller = br_hud_controller(name);\n'
        '        if (controller) return controller;\n'
        '        void *quota = iz_sd_size_binding(name);\n'
        '        if (quota) return quota;\n        void *watch = nx2_nvn_watch(name);')

# Bound the shared read-only error summary to bytes returned by the service.
replace("erpt.c", "for (u32 at = 0; at + 24 < got; at++) {",
        "for (u32 at = 0; got <= sizeof head && at + 10 <= got; at++) {")
replace("erpt.c", "const u32 len = head[at + 9] & 31;",
        """const u32 len = head[at + 9] & 31;
                    if (len != 9 || len > got - at - 10) continue;""")
replace("erpt.c", 'if (strncmp(code, "2168-", 5)) break;',
        'if (strncmp(code, "2168-", 5) || strspn(code + 5, "0123456789") != 4) break;')

# upstream 0.7.1, 8d87d27ea0: noplt permits RELRO to become read-only.
# Keep the resolved address in our own table without writing into the game.
replace("loader.c", "plt[i].target != (void *)unresolved && !nx2_tracein_count",
        "plt[i].target != (void *)unresolved && !nx2_noplt && !nx2_tracein_count")
# upstream 0.7.1, 6648fe5be0: SDK 20 adds a caller argument to manual lookup.
replace("loader.c", "static void *manual_lookup;",
        "static void *manual_lookup;\nstatic int manual_lookup_two_args;")
replace("loader.c", "        if (!v && manual_lookup) v = (void *)((u64 (*)(const char *))manual_lookup)(plt[i].name);",
        """        if (!v && manual_lookup) {
            v = manual_lookup_two_args
                ? (void *)((u64 (*)(const void *, const char *))manual_lookup)(NULL, plt[i].name)
                : (void *)((u64 (*)(const char *))manual_lookup)(plt[i].name);
        }""")
replace("loader.c", "    if (p) *p = &manual_lookup;",
        """    if (p) *p = &manual_lookup;
    manual_lookup_two_args =
        nx2_symbol("_ZN2nn2ro6detail18LookupGlobalManualEPKNS1_8RoModuleEPKc") != NULL ||
        (nx2_module_count > 0 && *(const u32 *)nx2_host(&nx2_modules[0], 0) == 1 &&
         nx2_symbol("_ZN2nn2ro6detail18LookupGlobalManualEPKc") == NULL);""")
replace("svc.c", '#include "nx2.h"', '#include "nx2.h"\n#include "module_query.inc"')
replace("svc.c", "    case 0x07:  // ExitProcess", "    case 0x06: return iz_query_game_memory(r);\n    case 0x07:  // ExitProcess")

replace("nx2.h", "#include <stdint.h>", '#include <stdint.h>\n#include "boot.h"')
replace("nx2.h", '#ifdef __SWITCH2__\n#define NX2_TOOL "nx2-relink"\n#else\n#define NX2_TOOL "nx-relink"\n#endif\n'
        '#define NX2_HOME "/" NX2_TOOL "/" NX2_NAME  // (as the file system service is given it)\n'
        '#define NX2_DIR "sdmc:" NX2_HOME "/"\n#define NX2_F(name) (NX2_DIR name)',
        '#define NX2_TOOL "nx2-brerun"\n#define NX2_HOME iz_home\n#define NX2_DIR iz_dir\n'
        '#define NX2_NAME iz_game_name\n#define NX2_F(name) iz_path(name)')
replace("nx2.h", "extern const Nx2Image nx2_images[];", "extern Nx2Image nx2_images[];")
replace("nx2.h", "    u32 nsvcs;\n} Nx2Image;", "    u32 nsvcs;\n    u64 prefix;\n} Nx2Image;")
replace("nx2.h", "extern const int nx2_whole;", "extern int nx2_whole;")
replace("nx2.h", "extern const unsigned nx2_module_count;", "extern unsigned nx2_module_count;")
replace("nx2.h", "  // 1: every line is on the card before nx2_log returns",
        "  // 1: wait briefly for the card after each line when log I/O is healthy")
replace("whole.c", '#include "nx2.h"', '#include "nso.h"')
replace("whole.c", "    const u64 page = 0x1000, shift = page;",
        "    const u64 page = IZ_NSO_PAGE;")
replace("whole.c", "        const u64 rw_end =",
        "        const u64 shift = im->prefix;\n        const u64 rw_end =")
replace("whole.c", "if (thunks_end > shift || (im->ro_off & (page - 1))",
        "if (!shift || shift != iz_nso_prefix_bytes(im->nsvcs) || thunks_end > shift || (im->ro_off & (page - 1))")
replace("whole.c", "(im->image_size + page - 1) & ~(page - 1)", "iz_nso_round_pages(im->image_size)")
replace("whole.c", "        u8 *nro = aligned_alloc(page, nro_size), *bss = aligned_alloc(page, bss_size);",
        "        u8 *nro = (u8 *)im->image - shift; /* The NSO decoder reserved the header and thunk pages. */\n"
        "        u8 *bss = aligned_alloc(page, bss_size);")
replace("whole.c", "        if (!nro || !bss) {", "        if (!bss) {")
replace("whole.c", "        memcpy(nro + shift, im->image, im->image_size);\n", "")
replace("nvnwatch.c", "    return (void *)loader_watched;",
        """    if (iz_game_nvn_native && !nogpu && !nx2_nvnlock) {
        nx2_log("[nvn] native NVN enabled in loader.cfg\\n");
        return NULL;
    }
    return (void *)loader_watched;""")
replace("main.c", "u64 host = 128ull << 20;",
        "u64 host = (u64)iz_loader_room_mib() << 20; /* Includes runtime ExeFS and RomFS staging. */")
replace("main.c", "const u64 keep = heap_given ? size : 512ull << 20, most = (u64)NX2_GAME_MB << 20;",
        "const u64 room = (u64)iz_loader_room_mib() << 20;\n"
        "    const u64 keep = heap_given ? size : (room > (512ull << 20) ? room : 512ull << 20);\n"
        "    const u64 most = (u64)NX2_GAME_MB << 20;")
replace("main.c", "int main(int argc, char **argv) {",
        "void iz_restore_host_heap(void) { heap_back(); }\n\nint nx2_game_main(int argc, char **argv) {")
replace("main.c", '#include "nx2.h"',
        '#include "nx2.h"\n#include "settings.h"\n#include "direct_ips.h"\n#include "preselected.h"\n#include "preselected_host.inc"\n#include "game_stack.inc"')
replace("main.c", "int nx2_game_main(int argc, char **argv) {",
        '#include "direct_boost.inc"\nint nx2_game_main(int argc, char **argv) {')
replace("main.c", '    if (nx2_load()) {',
        '''    u64 current_sp;
    __asm__ volatile("mov %0, sp" : "=r"(current_sp));
    IzRuntimeStack game_stack;
    if (!iz_runtime_stack_prepare(iz_memory.stack_bytes, current_sp, &game_stack)) {
        nx2_log("[stack] %s (result %x)\\n", game_stack.error, (u64)game_stack.result);
        nx2_crash(game_stack.error);
        nx2_log_end();
        heap_back();
        return 1;
    }
    if (game_stack.address)
        nx2_log("[stack] requested %u KiB; available below SP %u KiB; mapped %u KiB\\n",
                (u64)iz_memory.stack_bytes >> 10, game_stack.host_available >> 10, game_stack.size >> 10);
    if (br_load_program()) {
        if (!iz_runtime_stack_release(&game_stack)) {
            nx2_log("[stack] could not release the mapped stack after a load error\\n");
            nx2_log_flush();
            svcExitProcess();
            return 1;
        }''')
replace("main.c", '    nx2_start(envGetMainThreadHandle());',
        '    if (game_stack.address) {\n'
        '        nx2_log_flush();\n'
        '        iz_stack_enter(game_stack.address + game_stack.size, envGetMainThreadHandle());\n'
        '    }\n'
        '    nx2_start(envGetMainThreadHandle());')
replace("main.c", "    // The system gives a program one applet session",
        '    iz_ips_report(nx2_log);\n'
        '    if (!nx2_ownapplet) {\n'
        '        capture_preselected_user();\n'
        '        if (iz_game_startup_account == 0) nx2_log("[applet] the game selects its own user\\n");\n'
        '        else if (!nx2_preselected_has()) nx2_log("[applet] no verified cached launch profile\\n");\n'
        '    }\n'
        "    // The system gives a program one applet session")
replace("main.c", "    nx2_log_start();",
        '    nx2_log_start();\n'
        '    nx2_log("[nx2] requested loader room: %u MiB\\n", (u64)iz_loader_room_mib());\n'
        '    if (iz_hud_no_memory) nx2_log("[overlay] HUD allocation failed. Continuing without the panel.\\n");\n'
        '    if (iz_game_display_version[0])\n'
        '        nx2_log("[game] display version from NUP: %s\\n", iz_game_display_version);\n'
        '    if (iz_game_language_override)\n'
        '        nx2_log("[lang] requested %s\\n", (const char *)&iz_game_language_override);')
replace("main.c", """#ifndef NX2_GAME_APART_MB
#define NX2_GAME_APART_MB 0
#endif
#ifdef NX2_GAME_ROOM_MB  // (no figure was given for the game: this much of what there is stays outside what it is told of)
            const u64 slack = (u64)NX2_GAME_ROOM_MB << 20, apart = (u64)NX2_GAME_APART_MB << 20;
#else
            const u64 slack = 64ull << 20, apart = (u64)NX2_GAME_APART_MB << 20;
#endif
            u64 most = (u64)NX2_GAME_MB << 20;""",
        """            const u64 slack = (u64)iz_memory.slack_mib << 20;
            const u64 apart = (u64)iz_memory.apart_mib << 20;
            u64 most = (u64)iz_memory.heap_mib << 20;
            /* Sports Resort needs extra physical memory after the Joy-Con guide. */
            if (iz_game_title_id == IZ_SPORTS_RESORT_TITLE_ID && iz_memory.heap_mib > 8448)
                most = 8448ull << 20;
            /* Ocarina's 2802 MiB layout leaves over 128 MiB above its fixed heaps at this cap. */
            if (iz_game_title_id == IZ_OCARINA_TITLE_ID && iz_memory.apart_mib == 2802 &&
                iz_memory.heap_mib > 8958)
                most = 8958ull << 20;""")
replace("main.c", "#ifdef NX2_GAME_REMOTE_MB", "")
replace("main.c", "            {\n                u64 there = 0, held = 0;",
        "            if (iz_memory.remote_mib) {\n                u64 there = 0, held = 0;")
replace("main.c", "(u64)NX2_GAME_REMOTE_MB << 20", "(u64)iz_memory.remote_mib << 20")
replace("main.c", "#endif\n#ifdef NX2_GAME_SYSRES_KB", "")
replace("main.c", "            {\n                u64 there = 0;",
        "            if (iz_memory.system_kib) {\n                u64 there = 0;")
replace("main.c", "(u64)NX2_GAME_SYSRES_KB << 10", "(u64)iz_memory.system_kib << 10")
replace("main.c", "#endif\n        }\n#endif\n    }\n", "        }\n#endif\n    }\n")
replace("main.c", "    // the game's heap: half of what's free, 1 GB at most, in 2 MB steps as the kernel gives it",
        '    if (total && total < (8000ull << 20))\n'
        '        nx2_log("[nx2] The homebrew host has only %u MiB. A Switch 1 host can leave too little memory for a Switch 2 game.\\n",\n'
        '                total >> 20);\n\n'
        "    // the game's heap: half of what's free, 1 GB at most, in 2 MB steps as the kernel gives it")
replace("main.c", "            nx2_heap_live(heap_at, heap_host, most);",
        """            nx2_heap_live(heap_at, heap_host, most);
            if (iz_direct_reported_mib)
                nx2_log("[memory] Direct launch: reporting %u MiB of available heap at startup; actual heap ceiling %u MiB\\n",
                        (u64)iz_direct_reported_mib, most >> 20);""")
replace("main.c", '            nx2_log("[nx2] the game is told of %u MB', '            if (!iz_direct_reported_mib) nx2_log("[nx2] the game is told of %u MB')
replace("log.c", "#include <stdarg.h>", "#include <fcntl.h>\n#include <stdarg.h>")
replace("log.c", """#define RING (1u << 18)
static char ring[RING];
static u64 ring_in;  // bytes ever put (atomic)
static u64 ring_out;""", '#include "log_queue.inc"')
replace("log.c", "static volatile int quit, written;",
        """static int quit, written;
static int writer_started;
static bool writer_created;

static bool log_has_writer(void) {
    return __atomic_load_n(&writer_started, __ATOMIC_ACQUIRE);
}""")
replace("log.c", "static volatile int waiting;", "static int waiting;")
replace("log.c", "static volatile u64 flushed;   // bytes on the card (the writer's)",
        """static u64 flushed;  // last synced publication ordinal
static int log_io_unavailable;

static bool log_waits_for(u64 ordinal) {
    return log_has_writer() && !__atomic_load_n(&quit, __ATOMIC_ACQUIRE) &&
           !(__atomic_load_n(&log_producers, __ATOMIC_ACQUIRE) & log_closed_bit) &&
           !__atomic_load_n(&log_io_unavailable, __ATOMIC_ACQUIRE) &&
           __atomic_load_n(&flushed, __ATOMIC_ACQUIRE) < ordinal;
}""")
replace("log.c", "void nx2_log(const char *fmt, ...) {\n    char line[512];\n    int n = 0;\n    va_list ap;\n    va_start(ap, fmt);",
        "static void nx2_log_v(bool allow_wait, const char *fmt, va_list ap) {\n    char line[512];\n    int n = 0;")
replace("log.c", "    va_end(ap);\n    const u64 at =", "    const u64 at =")
replace("log.c", """    const u64 at = __atomic_fetch_add(&ring_in, (u64)n, __ATOMIC_SEQ_CST);
    for (int k = 0; k < n; k++) ring[(at + (u64)k) & (RING - 1)] = line[k];""",
        "    const u64 ordinal = log_publish(line, (size_t)n);")
replace("log.c", """    // ring, and the writer thread has it on the card in its own time.""",
        "    // queue when space is available. The writer thread handles it separately.")
replace("log.c", "    if (waiting)\n        for (int k = 0;",
        "    if (allow_wait && __atomic_load_n(&waiting, __ATOMIC_RELAXED))\n        for (int k = 0;")
# Routine output uses the existing queue. Explicit diagnostic and shutdown
# flushes still wait for the SD writer.
replace("loader.c", "    nx2_log_wait(1);", "    nx2_log_wait(nx2_debug != 0);")
replace("log.c", "void nx2_log_wait(int on) { waiting = on; }",
        """void nx2_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    nx2_log_v(true, fmt, ap);
    va_end(ap);
}

#ifdef __SWITCH2__
static void log_from_writer(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    nx2_log_v(false, fmt, ap);
    va_end(ap);
}
#endif

void nx2_log_wait(int on) { __atomic_store_n(&waiting, on, __ATOMIC_RELAXED); }""")
replace("log.c",
        """    // With the game running, the line is on the card before its caller goes on: a fault ends the program at once on a Switch 2, and
    // the lines of the 50 ms before it were lost with it. (Only system calls here: the writer thread does the writing.)""",
        """    // Give the writer a chance to sync the line before a sudden game exit.
    // Only the writer uses the C library or talks to the file system.""")
replace("log.c", "flushed < at + (u64)n", "log_waits_for(ordinal)")
replace("log.c", "const u64 upto = __atomic_load_n(&ring_in, __ATOMIC_SEQ_CST);", "const u64 upto = log_latest();")
replace("log.c", "flushed < upto", "log_waits_for(upto)")
replace("log.c", "svcSleepThread(waiting ? 500000 : 50000000);",
        """const bool urgent = __atomic_load_n(&waiting, __ATOMIC_RELAXED) &&
                            !__atomic_load_n(&log_io_unavailable, __ATOMIC_ACQUIRE);
        svcSleepThread(urgent ? 500000 : 50000000);""")
replace("log.c", "const int q = quit;", "const bool q = __atomic_load_n(&quit, __ATOMIC_ACQUIRE);")
replace("log.c", '    nx2_log("[nx2] the console is %s;', '    log_from_writer("[nx2] the console is %s;')
replace("log.c", """static Mutex flush_lock;
static void flush(void) {
    mutexLock(&flush_lock);
    const u64 in = __atomic_load_n(&ring_in, __ATOMIC_SEQ_CST);
    if (in - ring_out > RING) ring_out = in - RING;
    FILE *f = in == ring_out ? NULL : fopen(NX2_F("log.txt"), "a");
    if (!f) {
        mutexUnlock(&flush_lock);
        return;
    }
    while (ring_out < in) {
        const u32 at = (u32)(ring_out & (RING - 1));
        const u64 len = in - ring_out < RING - at ? in - ring_out : RING - at;
        fwrite(ring + at, 1, len, f);
        ring_out += len;
    }
    fflush(f);
    fsync(fileno(f));
    fclose(f);
    flushed = ring_out;
    mutexUnlock(&flush_lock);
}""", '#include "log_writer.inc"')
replace("log.c", """        flush();
        if (crash_now)""", """        if (q) log_drain();
        else flush();
        if (crash_now)""")
replace("log.c",
        "    if (R_SUCCEEDED(threadCreate(&writer, writer_main, NULL, NULL, 0x10000, 0x2C, -2))) threadStart(&writer);",
        "    log_start_writer();")
replace("log.c", """// The program goes back to where it was started from (main's return): its run ended well.
void nx2_log_end(void) {
    flush();
    remove(NX2_F("running"));
}

// (callable from a thread of the game's: only system calls here)
void nx2_exit(void) {
    quit = 1;
    for (int k = 0; k < 100 && !written; k++) svcSleepThread(20000000);
    svcExitProcess();
    for (;;) {
    }
}""", """static _Noreturn void log_exit_process(void) {
    svcExitProcess();
    for (;;) {}
}

// Host return can release the runtime only after its worker has exited.
void nx2_log_end(void) {
    __atomic_store_n(&quit, 1, __ATOMIC_RELEASE);
    if (log_has_writer()) {
        if (R_FAILED(waitSingleHandle(writer.handle, 2000000000ull)))
            log_exit_process();
        __atomic_store_n(&writer_started, 0, __ATOMIC_RELEASE);
    } else {
        bool crash_attempted = false;
        log_drain();
        log_finish_run(&crash_attempted);
    }
    if (writer_created) {
        if (R_FAILED(threadClose(&writer))) log_exit_process();
        writer_created = false;
    }
}

// A game SDK thread can poll the completion flag or exit, using system calls only.
void nx2_exit(void) {
    __atomic_store_n(&quit, 1, __ATOMIC_RELEASE);
    if (log_has_writer()) {
        for (int k = 0; k < 100 && !__atomic_load_n(&written, __ATOMIC_ACQUIRE); k++)
            svcSleepThread(20000000);
    }
    log_exit_process();
}""")
replace("log.c", '    mkdir("sdmc:/" NX2_TOOL, 0777);\n    mkdir("sdmc:" NX2_HOME, 0777);\n', "")
replace("log.c", "void nx2_log_start(void) {", """static void log_start_writer(void) {
    if (R_SUCCEEDED(threadCreate(&writer, writer_main, NULL, NULL, 0x10000, 0x2C, -2))) {
        writer_created = true;
        if (R_SUCCEEDED(threadStart(&writer))) {
            __atomic_store_n(&writer_started, 1, __ATOMIC_RELEASE);
            return;
        }
        if (R_SUCCEEDED(threadClose(&writer))) writer_created = false;
    }
    __atomic_store_n(&log_io_unavailable, 1, __ATOMIC_RELEASE);
}

#include "log_rotation.inc"

void nx2_log_start(void) {""")
replace("log.c", '    remove(NX2_F("log.prev.txt"));\n    rename(NX2_F("log.txt"), NX2_F("log.prev.txt"));',
        '    const bool rotated = iz_log_rotate();')
replace("log.c", """static void crash_file(const char *why, const char *detail, const char *log_path) {
    FILE *out = fopen(NX2_F("crash.txt"), "w");
    if (!out) return;""",
        """#include "crash_report.inc"

static bool crash_file(const char *why, const char *detail, const char *log_path, CrashRun run) {
    FILE *out = crash_open_report();
    if (!out) return false;""")
replace("log.c", '    fprintf(out, "port:     %s\\n", NX2_NAME);',
        '    fprintf(out, "run:      %lld %llu\\n", run.began, run.token);\n'
        '    fprintf(out, "BreRun:   %s\\n", IZ_NUP_VERSION);\n'
        '    fprintf(out, "port:     %s\\n", NX2_NAME);')
replace("log.c", "To report this, send this file as it is. It has no personal data: the port's own log follows.",
        "The runtime log follows.")
replace("log.c", """    FILE *in = fopen(log_path, "rb");
    if (in) {
        static char block[0x4000];
        size_t n;
        while ((n = fread(block, 1, sizeof block, in)) > 0) fwrite(block, 1, n, out);
        fclose(in);
    }
    fclose(out);""",
        """    FILE *in = fopen(log_path, "rb");
    bool ok = true;
    if (in) {
        static char block[0x4000];
        size_t n;
        while (ok && (n = fread(block, 1, sizeof block, in)) > 0)
            ok = fwrite(block, 1, n, out) == n;
        ok = ok && !ferror(in);
        if (fclose(in)) ok = false;
    } else if (errno == ENOENT) {
        ok = fputs("The game did not leave a runtime log.\\n", out) >= 0;
    } else ok = false;
    return crash_finish_report(out, ok && fputs(crash_footer, out) >= 0);""")
replace("log.c", "static void writer_main(void *arg) {", """static void log_finish_run(bool *crash_attempted) {
    const char *why = crash_why;
    if (why && !*crash_attempted) {
        *crash_attempted = true;
        crash_file(why, NULL, NX2_F("log.txt"), active_crash_run);
    }
    remove(NX2_F("running"));
}

static void writer_main(void *arg) {""")
replace("log.c", "    int closed_said = 0;", "    int closed_said = 0;\n    bool crash_attempted = false;")
replace("log.c", """        if (crash_now) {
            crash_file(crash_why, NULL, NX2_F("log.txt"));
            remove(NX2_F("running"));""",
        """        extern int iz_overlay_flush(void);
        extern int iz_ips_flush(void);
        if (!crash_now && iz_ips_flush()<0)
            log_from_writer("[overlay] IPS selection failed. Check file and overlaps.\\n");
        if (!crash_now && iz_overlay_flush()<0)
            log_from_writer("[overlay] Could not save the selected view.\\n");
        if (crash_now) {
            log_finish_run(&crash_attempted);""")
replace("log.c", """            if (crash_why) crash_file(crash_why, NULL, NX2_F("log.txt"));
            remove(NX2_F("running"));
            written = 1;
            for (;;) svcSleepThread(1000000000);""",
        """            log_finish_run(&crash_attempted);
            __atomic_store_n(&written, 1, __ATOMIC_RELEASE);
            return;""")
replace("log.c", '    FILE *left = fopen(NX2_F("running"), "rb");',
        '    const bool recovered = crash_recover_reports();\n    FILE *left = fopen(NX2_F("running"), "rb");')
replace("log.c", """        long long began = 0;
        if (fscanf(left, "%lld", &began) != 1) began = 0;
        fclose(left);""",
        """        CrashRun run = {0};
        if (fscanf(left, "%lld %llu", &run.began, &run.token) < 1) run.began = 0;
        fclose(left);
        const long long began = run.began;""")
replace("log.c", '        const int fault = began ? nx2_erpt_last(record, sizeof record, began, ended) : -1;\n        if (fault > 0) {',
        '        const bool saved_before = crash_reported(run);\n'
        '        const int fault = saved_before ? 0 : began ? nx2_erpt_last(record, sizeof record, began, ended) : -1;\n'
        '        if (saved_before) {\n'
        '            before = "[nx2] the previous run already has a saved crash report.\\n";\n'
        '        } else if (fault > 0) {')
replace("log.c", """    FILE *mark = fopen(NX2_F("running"), "wb");
    if (mark) {
        fprintf(mark, "%lld" "\\n", (long long)time(NULL));""",
        """    active_crash_run = (CrashRun){(long long)time(NULL), (unsigned long long)armGetSystemTick()};
    FILE *mark = fopen(NX2_F("running"), "wb");
    if (mark) {
        fprintf(mark, "%lld %llu\\n", active_crash_run.began, active_crash_run.token);""")
replace("log.c",
        '            crash_file("the console closed the program for a fault", record, NX2_F("log.txt"));\n'
        '            before = "[nx2] the run before this one ended in a fault, by the console\'s own record: <folder>/crash.txt has its log" "\\n";',
        '            const bool saved = crash_file("the console closed the program for a fault", record, NX2_F("log.txt"), run);\n'
        '            before = saved ? "[nx2] the previous run ended in a fault. See <folder>/crash.txt.\\n" :\n'
        '                "[nx2] the previous run ended in a fault. Could not confirm a new crash report.\\n";')
replace("log.c",
        '            crash_file("the run ended with no word to the program, and the console\'s records couldn\'t be asked: it was closed from the HOME menu, "\n'
        '                       "or the console was turned off, or it ended in a fault", NULL, NX2_F("log.txt"));\n'
        '            before = "[nx2] the run before this one ended with no word; the console\'s records couldn\'t be asked: <folder>/crash.txt has its log" "\\n";',
        '            const bool saved = crash_file("the run ended with no word to the program, and the console\'s records couldn\'t be asked: it was closed from the HOME menu, "\n'
        '                       "or the console was turned off, or it ended in a fault", NULL, NX2_F("log.txt"), run);\n'
        '            before = saved ? "[nx2] the console could not classify the previous exit. See <folder>/crash.txt.\\n" :\n'
        '                "[nx2] the console could not classify the previous exit. Could not confirm a new crash report.\\n";')
replace("log.c", "    if (before) nx2_log(\"%s\", before);",
        '#ifdef IZ_NUP_VERSION\n'
        '    nx2_log("[build] NX2 BreRun %s | runtime %s\\n", IZ_NUP_VERSION, NX2_VERSION);\n'
        '#endif\n'
        '    if (!recovered) nx2_log("[nx2] could not finish rotating the crash reports.\\n");\n'
        '    if (!rotated) nx2_log("[log] previous runtime logs were kept; rotation deferred.\\n");\n'
        '    if (before) nx2_log("%s", before);')
replace("gl2.c", "static const char mine[] = NX2_NAME;", "const char *mine = NX2_NAME;")
replace("menu2.c", '"Juego: " NX2_NAME "   (en pausa)"', "NX2_NAME")

for source, indent, pattern in (
    ("control.c", "        ", "control-%016llx.bin"),
    ("erpt.c", "            ", "reports/%02u.bin"),
    ("nvn2.c", "            ", "missing-%u-%c.bin"),
    ("nvn2.c", "        ", "shader/%016llx.glsl"),
):
    replace(source, f'char name[64];\n{indent}snprintf(name, sizeof name, NX2_F("{pattern}"),',
            f'char name[FS_MAX_PATH];\n{indent}snprintf(name, sizeof name, "%s{pattern}", iz_dir,')

replace("rom.c", "#define ROM_IMAGES 41", "#define LEGACY_ROM_IMAGES 41\n#define ROM_IMAGES (1 + NUP_ADDON_LIMIT)")
replace("rom.c", "index < ROM_IMAGES && image_count < ROM_IMAGES",
        "index < LEGACY_ROM_IMAGES && image_count < ROM_IMAGES")
replace("rom.c", '#include "nx2.h"', '#include "nx2.h"\n#include "rom_io.h"')
replace("rom.c", "static Image images[ROM_IMAGES];",
        "static Image images[ROM_IMAGES];\nstatic const FsFile *directory_image;")
replace("rom.c", "        if (part >= im->parts) return 0x2EE202;",
        "        if (part >= im->parts) return 0x2EE202;\n"
        "        const FsFile *files = im == images && directory_image ? directory_image : im->part;")
replace("rom.c", "fsFileRead(&im->part[part], (s64)in, bounce, take, FsReadOption_None, &n)",
        "iz_read_rom_file(&files[part], (s64)in, bounce, take, &n)")
replace("rom.c", "fsFileRead(&im->part[part], (s64)in, to, take, FsReadOption_None, &n)",
        "iz_read_rom_file(&files[part], (s64)in, to, take, &n)")
replace("rom.c", "while (__atomic_exchange_n(&bounce_lock, 1, __ATOMIC_ACQUIRE)) svcSleepThread(0);",
        "while (__atomic_exchange_n(&bounce_lock, 1, __ATOMIC_ACQUIRE)) svcSleepThread(100000);")
replace("rom.c", 'static char path[FS_MAX_PATH] = NX2_HOME "/romfs.bin";\n    image_open(&images[0], path);',
        'char path[FS_MAX_PATH];\n    snprintf(path, sizeof path, "%s/romfs.bin", iz_content_home);\n'
        '    const u64 virtual_size = iz_rom_size(0);\n'
        '    directory_image = virtual_size ? NULL : iz_directory_image(&images[0].size, &images[0].part_size, &images[0].parts);\n'
        '    if (virtual_size) images[0] = (Image){.size = (s64)virtual_size, .ok = 1};\n'
        '    else if (directory_image) images[0].ok = 1;\n'
        '    else image_open(&images[0], path);')
replace("rom.c", "    mods_open(&images[0]);", """    mods_open(&images[0]);
    if (virtual_size) {
        if (iz_rom_addons_disabled()) nx2_log("[rom] add-on content disabled in loader.cfg\\n");
        for (unsigned i = 0; i < iz_rom_addon_count(); ++i) {
            Image *image = &images[image_count++];
            *image = (Image){.ok = 1, .size = (s64)iz_rom_size(i + 1), .index = iz_rom_addon_index(i)};
            nx2_log("[rom] add-on content %u from NUP: %u KiB\\n", (u64)image->index, (u64)image->size >> 10);
        }
        return;
    }""")
replace("rom.c", 'const char *head = NX2_HOME "/aoc";', 'char head[FS_MAX_PATH];\n        snprintf(head, sizeof head, "%s/aoc", iz_content_home);')
replace("rom.c", """static u32 rom_read(Image *im, u64 offset, u8 *to, u64 size, u64 *got) {
    *got = 0;""", """static u32 rom_read(Image *im, u64 offset, u8 *to, u64 size, u64 *got) {
    *got = 0;
    if (iz_rom_size(0)) {
        if (!iz_rom_read((unsigned)(im - images), offset, to, size)) return 0x2EE202;
        *got = size;
        return 0;
    }""")
replace("rom.c", "if (id >> 12 == 0x0100000000000ull)",
        "if (id >> 12 == 0x0100000000000ull || id >> 12 == 0x0400000000000ull)")
# OpenDataStorageWithProgramIndex follows upstream PR #24 (MIT, ptichalouf).
replace("rom.c", "static const u8 *data_of(const u8 *m, u64 *buf, u64 *buf_size) {",
        "static const u8 *data_bounds(const u8 *m, u64 *buf, u64 *buf_size, u32 *end) {")
replace("rom.c", "    *buf = *buf_size = 0;\n    if (w0 >> 24 & 15) {",
        """    *buf = *buf_size = 0;
    if (end) *end = 0;
    if (w0 >> 24 & 15) {
        if (o > 0x100 - 12) return m + 0x100;""")
replace("rom.c", "    return m + ((o + 15) & ~15u);\n}",
        """    const u32 start = (o + 15) & ~15u;
    if (end) {
        const u32 limit = o + (w1 & 0x3ffu) * 4;
        *end = limit < 0x100 ? limit : 0x100;
    }
    return m + (start < 0x100 ? start : 0x100);
}

static const u8 *data_of(const u8 *m, u64 *buf, u64 *buf_size) {
    return data_bounds(m, buf, buf_size, NULL);
}""")
replace("rom.c", """    if (!images[0].ok || (type != 4 && type != 6)) return 0;  // (a request, with or without a context: not a control message)
    u64 buf, buf_size;
    const u8 *d = data_of(m, &buf, &buf_size);
    if (d + 32 > m + 0x100) return 0;""",
        """    if (type != 4 && type != 6) return 0;
    u64 buf, buf_size;
    u32 end;
    const u8 *d = data_bounds(m, &buf, &buf_size, &end);
    const u32 start = (u32)(d - m);
    if (start > 0x100 - 32) return 0;""")
replace("rom.c", "    if (object < ROM_OBJECT || object >= ROM_OBJECT + image_count) {\n"
        "        if (kind != 1 || !has_cmd) return 0;",
        """    const bool storage = object >= ROM_OBJECT && object < ROM_OBJECT + image_count;
    if (!storage && kind == 1 && cmd == 205) {  // OpenDataStorageWithProgramIndex(u8)
        const u32 payload_size = rd32(d) >> 16;
        if (d[1] || payload_size < 17 || end < start + 16 + payload_size) return 0;
        const u32 index = d[32];
        const bool found = images[0].ok && images[0].size > 0 && (!index || index == iz_rom_program_index);
        nx2_log("[rom] program index %u (loaded %u): %s\\n", (u64)index,
                (u64)iz_rom_program_index, found ? "using game RomFS" : "RomFS not found");
        answer(m, found ? 0 : 0x7D402, NULL, 0, found ? ROM_OBJECT : 0);
        return 1;
    }
    if (!images[0].ok) return 0;
    if (!storage) {
        if (kind != 1 || !has_cmd) return 0;""")
replace("rom.c", 'if (image_count < 2 || (type != 4 && type != 6)) return 0;',
        'if ((!images[0].ok && image_count < 2 && !iz_rom_addons_disabled()) || (type != 4 && type != 6)) return 0;')
# upstream 0.7.1, 6e22969ea8: a mounted game with no DLC must report zero,
# not the donor's DLC. Keep BreRun's explicit add-on switch authoritative.
replace("rom.c", "count = image_count - 1;",
        "count = !iz_rom_addons_disabled() && image_count > 1 ? image_count - 1 : 0;")
replace("rom.c", "// was started over; the game is told of the ones on the card instead. Asked only when there are some: without any, the service's\n"
        "// own answers stand.",
        "// was started over; the game is told only of its own card content, including zero when absent or disabled.")
replace("rom.c", "        const u32 from = rd32(q + 16), want = rd32(q + 20);",
        "        if (q + 24 > m + 0x100) return 0;\n"
        "        const u32 from = rd32(q + 16), want = rd32(q + 20);")
replace("rom.c",
        'nx2_log("[rom] the SDK asks for data %x: add-on content %u, given the file on the card\\n", id, (u64)images[k].index);',
        'nx2_log("[rom] the SDK asks for data %x: add-on content %u, served from %s\\n", id, '
        '(u64)images[k].index, iz_rom_size(0) ? "the NUP" : "the card");')
rom = (output / "rom.c").read_text()
start = rom.index("// ---------------------------------------------------------------- <folder>/mods:")
replace("rom.c", rom[start:rom.index("static u32 buf_mode;", start)], '#include "direct_overlay.inc"\n\n')
replace("rom.c", "static void mods_start(void);\n", "")
replace("rom.c", '#define SAVE_DIR NX2_HOME "/save"', '#define SAVE_DIR iz_save_dir')

replace("rom.c", "static u32 save_objects[SAVE_OBJECTS];",
        "static u64 save_objects[SAVE_OBJECTS];  /* Filesystem kind above the domain object ID. */")
replace("rom.c", """static struct {
    u32 real;  // the object in the host's session (0: a free place)
    u8 fs;     // the file system itself: its paths get the folder, and closing it closes nothing of the host's
} lent[LENT];""", """typedef struct {
    u32 real, fs;  /* Filesystem kind and access flags are copied with the host object. */
    u64 title;
} LentSave;
static LentSave lent[LENT];""")
replace("rom.c", "static u32 lend(u32 real, int fs)", "static u32 lend(u32 real, u32 fs, u64 title)")
replace("rom.c", "    while (__atomic_exchange_n(&lent_lock, 1, __ATOMIC_ACQUIRE)) svcSleepThread(0);",
        "    while (__atomic_exchange_n(&lent_lock, 1, __ATOMIC_ACQUIRE)) svcSleepThread(100000);")
replace("rom.c", "        if (!lent[k].real) lent[k].real = real, lent[k].fs = (u8)fs, id = LENT_OBJECT + k;",
        """        if (!lent[k].real) {
            lent[k] = (LentSave){real, fs, title};
            id = LENT_OBJECT + k;
        }""")
replace("rom.c", "void nx2_save_open(void) {", """static bool find_lent_save(u32 object, bool close, LentSave *save) {
    if (object < LENT_OBJECT || object >= LENT_OBJECT + LENT) return false;
    const u32 slot = object - LENT_OBJECT;
    while (__atomic_exchange_n(&lent_lock, 1, __ATOMIC_ACQUIRE)) svcSleepThread(100000);
    *save = lent[slot];
    if (close) lent[slot].real = 0;
    __atomic_store_n(&lent_lock, 0, __ATOMIC_RELEASE);
    return save->real != 0;
}

void nx2_save_open(void) {""")
replace("rom.c", "void nx2_save_open(void) {\n    FsFileSystem *sd = fsdevGetDeviceFileSystem(\"sdmc\");\n    if (!sd) return;",
        '#include "save_storage.inc"\n#include "save_guest_path.h"\n\nvoid nx2_save_open(void) {\n'
        '    FsFileSystem *sd = fsdevGetDeviceFileSystem("sdmc");\n'
        '    if (!sd) return;\n    cache_setup(sd);')
replace("rom.c", "static int in_folder(u8 *m, u32 cmd, int plain, char (*paths)[0x301]) {",
        """static int in_folder(u8 *m, u32 cmd, int plain, u32 fs, u64 title, char (*paths)[0x301]) {
    if (cmd == 16) return plain && inline_save_input_size(m) == 16;  /* GetFileSystemAttribute. */
    char directory[FS_MAX_PATH];
    if (fs == SdForeignFilesystem) {
        if (!foreign_save_path(title, directory)) return 0;
    } else if (fs >= SdCacheFilesystem && !cache_folder(directory, (u16)(fs - SdCacheFilesystem))) return 0;
    const char *folder = fs >= SdCacheFilesystem ? directory : SAVE_DIR;""")
replace("rom.c", "        for (const char *p = SAVE_DIR; *p; p++) to[n++] = *p;",
        "        for (const char *p = folder; ok && *p; p++) {\n"
        "            if (n >= 0x300) ok = 0;\n"
        "            else to[n++] = *p;\n        }")
replace("rom.c", """        if (!from || !size || from[0] != '/') ok = 0;
        for (u32 i = 0; ok && i < size && from[i]; i++) {
            if (from[i] == '.' && from[i + 1] == '.') ok = 0;  // (nothing above the folder)""",
        """        if (!iz_save_guest_path_valid(from, size)) ok = 0;
        for (u32 i = 0; ok && i < size && from[i]; i++) {""")
replace("rom.c", "    for (u32 k = 0; ok && k < count; k++) {\n        const u32 w = rd32(x + k * 8);",
        "    if (fs == SdForeignFilesystem && count != 1) return 0;\n"
        "    for (u32 k = 0; ok && k < count; k++) {\n        const u32 w = rd32(x + k * 8);")
replace("rom.c", "            else to[n++] = from[i];",
        "            else if (fs == SdForeignFilesystem && (from[i] == '\\\\' || from[i] == ':')) ok = 0;\n"
        "            else to[n++] = from[i];")
replace("rom.c", "int nx2_save_before(u8 *m, char (*paths)[0x301], u32 *handle) {",
        "int nx2_save_before(u8 *m, char (*paths)[0x301], u32 *handle, u32 *opening_fs) {")
replace("rom.c", """    if (object >= LENT_OBJECT && object < LENT_OBJECT + LENT && lent[object - LENT_OBJECT].real) {  // one of the host's, lent
        const u32 k = object - LENT_OBJECT;
        if (lent[k].fs) {
            if (kind == 2) {  // the file system closed: the host's stays open
                lent[k].real = 0;
                answer(m, 0, NULL, 0, 0);
                return 3;
            }
            if (!in_folder(m, cmd, kind == 1 && has_cmd, paths)) {
                answer(m, 0x2EE202, NULL, 0, 0);
                return 3;
            }
        }
        wr32(d + 4, lent[k].real);
        if (kind == 2) lent[k].real = 0;  // (a file or a folder closed: the host's object goes with this message)
        *handle = host_fs->session;
        return 5;
    }""", """    LentSave save;
    if (find_lent_save(object, kind == 2, &save)) {
        const u32 fs = save.fs & ~(SdReadOnlyObject | SdDirectoryObject);
        const bool readonly = (save.fs & SdReadOnlyObject) != 0;
        const bool directory = (save.fs & SdDirectoryObject) != 0;
        if (readonly && kind != 2 && (!has_cmd || kind != 1 || !save_read_command(fs != 0, directory, cmd, d, m + 0x100))) {
            answer(m, 0x2EE202, NULL, 0, 0);
            return 3;
        }
        if (fs) {
            if (kind == 2) {  /* Closing a lent filesystem leaves the host's filesystem open. */
                answer(m, 0, NULL, 0, 0);
                return 3;
            }
            if (!in_folder(m, cmd, kind == 1 && has_cmd, fs, save.title, paths)) {
                answer(m, 0x2EE202, NULL, 0, 0);
                return 3;
            }
        }
        wr32(d + 4, save.real);
        *handle = host_fs->session;
        if (readonly && fs && (cmd == 8 || cmd == 9))
            *opening_fs = SdReadOnlyObject | (cmd == 9 ? SdDirectoryObject : 0);
        return 5;
    }""")
replace("rom.c", "    int mine = -1;\n    for (int k = 0; k < SAVE_OBJECTS; k++)\n"
        "        if (object && save_objects[k] == object) mine = k;",
        """    int mine = -1;
    u64 mounted = 0;
    for (int k = 0; object && k < SAVE_OBJECTS; ++k) {
        const u64 entry = __atomic_load_n(&save_objects[k], __ATOMIC_RELAXED);
        if ((u32)entry == object) { mine = k; mounted = entry; break; }
    }""")
replace("rom.c", "(command 51, below: it is given the same folder)", "(command 51, below)")
replace("rom.c",
        'nx2_log("[save] the SDK asks how large the game\'s cache storage is (command 34): told of 2 GB; '
        'it is kept with the saved data, in %s" "\\n", SAVE_DIR);',
        'nx2_log("[save] the SDK asks how large the game\'s cache storage is (command 34): told of 2 GB\\n");')
replace("rom.c", "        if (host_fs) {\n            const u32 id = lend(host_fs->object_id, 1);",
        """        u32 fs = SdSaveFilesystem;
        const u8 *attr = save_request_attribute(m, d);
        if (!attr) {
            answer(m, 0x2EE202, NULL, 0, 0);
            return 3;
        }
        const u8 save_type = attr[offsetof(FsSaveDataAttribute, save_data_type)];
        const u64 requested = rd64(attr + offsetof(FsSaveDataAttribute, application_id));
        const u64 title = requested & ~0xfffull;
        if (requested != FS_SAVEDATA_CURRENT_APPLICATIONID && title != iz_game_title_id) {
            const bool readonly = cmd == 53;
            const bool exists = readonly && (save_type == FsSaveDataType_Account || save_type == FsSaveDataType_Device) &&
                                foreign_save_exists(title, paths[0]);
            const u32 id = exists ? lend(host_fs->object_id, SdForeignFilesystem | SdReadOnlyObject, title) : 0;
            if (save_logged < 24) {
                ++save_logged;
                nx2_log("[save] %s request for title %x: %s\\n", readonly ? "read-only" : "write",
                        requested, id ? "opened from SD" : "denied");
            }
            answer(m, id ? 0 : exists ? 0x2EE202 : 0x7D402, NULL, 0, id);
            return 3;
        }
        if (save_type == FsSaveDataType_Cache) {
            const u16 index = (u16)rd32(attr + offsetof(FsSaveDataAttribute, save_data_index));
            const u32 rc = ensure_cache_directory(index);
            if (rc) {
                answer(m, rc, NULL, 0, 0);
                return 3;
            }
            fs = SdCacheFilesystem + index;
            nx2_log("[save] mounting SD-backed cache index %u\\n", (u64)index);
        }
        if (host_fs) {
            const u32 id = lend(host_fs->object_id, fs, 0);""")
replace("rom.c", '            nx2_log("[save] the SDK asks for the program\'s save data (command %u): '
        'given the host\'s file system of the card, in %s\\n", (u64)cmd, SAVE_DIR);',
        '            if (fs == SdSaveFilesystem)\n'
        '                nx2_log("[save] the SDK asks for the program\'s save data (command %u): '
        'given the host\'s file system of the card, in %s\\n", (u64)cmd, SAVE_DIR);')
replace("rom.c", '        nx2_log("[save] the SDK asks for the program\'s save data (command %u): '
        'given the card\'s file system, in %s\\n", (u64)cmd, SAVE_DIR);',
        '        *opening_fs = fs;\n'
        '        if (fs == SdSaveFilesystem)\n'
        '            nx2_log("[save] the SDK asks for the program\'s save data (command %u): '
        'given the card\'s file system, in %s\\n", (u64)cmd, SAVE_DIR);')
replace("rom.c", "        save_objects[mine] = 0;",
        "        __atomic_compare_exchange_n(&save_objects[mine], &mounted, 0, false,\n"
        "                                    __ATOMIC_RELAXED, __ATOMIC_RELAXED);")
replace("rom.c", "if (in_folder(m, cmd, kind == 1 && has_cmd, paths)) return 2;",
        "if (in_folder(m, cmd, kind == 1 && has_cmd, (u32)(mounted >> 32), 0, paths)) return 2;")
replace("rom.c", "void nx2_save_after(u8 *m, int how) {", "void nx2_save_after(u8 *m, int how, u32 opening_fs) {")
replace("rom.c", "const u32 id = lend(rd32(d + 32), 0);",
        "const u32 id = lend(rd32(d + 32), opening_fs & (SdReadOnlyObject | SdDirectoryObject), 0);")
replace("rom.c", "    for (int k = 0; k < SAVE_OBJECTS; k++)\n        if (!save_objects[k]) {\n"
        "            save_objects[k] = object;\n            return;\n        }",
        """    const u64 mounted = ((u64)opening_fs << 32) | object;
    for (int k = 0; object && k < SAVE_OBJECTS; ++k) {
        u64 empty = 0;
        if (__atomic_compare_exchange_n(&save_objects[k], &empty, mounted, false,
                                        __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return;
    }""")
replace("nx2.h", "int nx2_save_before(u8 *message, char (*paths)[0x301], u32 *handle);\n"
        "void nx2_save_after(u8 *message, int how);",
        "int nx2_save_before(u8 *message, char (*paths)[0x301], u32 *handle, u32 *opening_fs);\n"
        "void nx2_save_after(u8 *message, int how, u32 opening_fs);\n"
        "bool iz_has_sd_cache_storage(void);\nu32 iz_create_cache_storage(s32 index, s64 data_size, s64 journal_size);")
# Session names for purchase objects carry a suffix. Only the root
# service implements the add-on catalog commands.
replace("svc.c", "static void send_sync(u64 *r, const char *module, u64 off, int log) {",
        """static int iz_addon_service(const char *service) {
    return service[0] == 'a' && service[1] == 'o' && service[2] == 'c' &&
           service[3] == ':' && service[4] && !service[5];
}

static void send_sync(u64 *r, const char *module, u64 off, int log) {""")
replace("svc.c", "who[0] == 'a' && who[1] == 'o' && who[2] == 'c' && nx2_aoc_ipc(m)",
        "iz_addon_service(who) && nx2_aoc_ipc(m)")

replace("svc.c", "    u32 save_handle = 0;", "    u32 save_handle = 0, opening_fs = 0;")
replace("svc.c", "nx2_save_before(m, save_paths, &save_handle)",
        "nx2_save_before(m, save_paths, &save_handle, &opening_fs)")
replace("svc.c", "nx2_save_after(m, save);", "nx2_save_after(m, save, opening_fs);")
replace("gl2.c", 'void *nx2_override(const char *name) {',
        '#include "direct_read.inc"\nvoid *nx2_override(const char *name) {')
replace("gl2.c", '        extern void *nx2_nvn_watch(const char *name);',
        '        void *read_binding = iz_direct_read_binding(name);\n'
        '        if (read_binding) return read_binding;\n'
        '        extern void *nx2_nvn_watch(const char *name);')

replace("gl2.c", "        if (watch) return watch;",
        "        if (watch) return watch;\n"
        '        if (!strcmp(name, "_ZN2nn2fs18CreateCacheStorageEill") && iz_has_sd_cache_storage())\n'
        "            return iz_create_cache_storage;")

replace("svc.c", "static u32 applet_sdk, applet_host, applet_proxy;",
        'static u32 applet_sdk, applet_host, applet_proxy;\n#include "language_ipc.inc"\n#include "preselected.h"')
replace("svc.c", "static void session_forget(u32 h) {",
        "static void language_ns_forget(u32 handle, u32 object);\n"
        "static void session_forget(u32 h) {\n"
        "    if (iz_game_language_override) language_ns_forget(h, 0);")
replace("svc.c", "    applet_host = p->session, applet_proxy = p->object_id, applet_sdk = sdk_handle;",
        """    applet_host = p->session, applet_proxy = p->object_id, applet_sdk = sdk_handle;
    nx2_preselected_reset(0);
    {
        Service *functions = appletGetServiceSession_Functions();
        language_host_functions = serviceIsActive(functions) && functions->session == applet_host ?
            functions->object_id : 0;
        __atomic_store_n(&language_functions, 0, __ATOMIC_RELAXED);
    }""")
replace("svc.c", "    const u32 rc = forced ? 0 : svcSendSyncRequest(h);",
        """    const LanguageRequest language = language_request(m, q, (u32)r[0], type, cmd, who);
    if (language.call == AppletSwitchProgram) {
        nx2_log("[applet] Direct does not support ExecuteProgram. Closing before switching applications.\\n");
        nx2_crash("This game requested a different program. Direct cannot switch programs. Try LayeredFS.");
        nx2_exit();
    }
    if (language.call == AppletDisplayVersion) {
        nx2_ipc_answer(m, 0, (const u8 *)iz_game_display_version, sizeof(iz_game_display_version), 0);
        if (language_report_once(7))
            nx2_log("[applet] GetDisplayVersion returned %s from NUP\\n", iz_game_display_version);
        r[0] = 0;
        return;
    }
    const u32 rc = forced ? 0 : svcSendSyncRequest(h);
    language_reply(m, language, (u32)r[0], rc);
    if (!rc && presel_inflight && nx2_preselected_after(m, presel_inflight))
        nx2_log("[applet] restored the verified launch profile after result 0x480\\n");""")
replace("svc.c", "    static u32 applet_said;",
        """    if (applet_sdk && h == applet_sdk && nx2_preselected_has() &&
        nx2_preselected_before(m, applet_proxy, &presel_inflight)) {
        r[0] = 0;
        return;
    }
    static u32 applet_said;""")
replace("svc.c", "    char save_paths[2][0x301];",
        "    int presel_inflight = NX2_PRESEL_INFLIGHT_NONE;\n    char save_paths[2][0x301];")
replace("svc.c", '    const u8 *q = payload(m, "SFCI");\n    const u32 type = rd32(m) & 0xFFFF;',
        '    const u32 type = rd32(m) & 0xFFFF;\n'
        '    const u8 *q = type >= 16 ? NULL : payload(m, "SFCI");')
replace("svc.c", '    u32 result = a ? rd32(a + 8) : 0, got = rc ? 0 : answer_handle(m);',
        '    /* TIPC can leave a stale CMIF header beyond its actual response. */\n'
        '    u32 result = is_sm && type >= 16 && !rc ? short_result(m) : a ? rd32(a + 8) : 0;\n'
        '    u32 got = rc ? 0 : answer_handle(m);')
replace("svc.c",
        "        const u64 now = n == 0x2C ? __atomic_add_fetch(&mapped, rc ? 0 : r[1], __ATOMIC_RELAXED) : "
        "__atomic_sub_fetch(&mapped, rc ? 0 : r[1], __ATOMIC_RELAXED);",
        """        u64 now;
        if (rc) {
            now = __atomic_load_n(&mapped, __ATOMIC_RELAXED);
        } else if (n == 0x2C) {
            now = __atomic_add_fetch(&mapped, r[1], __ATOMIC_RELAXED);
        } else {
            /* The kernel can unmap pages outside the ranges counted here. */
            u64 current = __atomic_load_n(&mapped, __ATOMIC_RELAXED);
            do {
                now = current > r[1] ? current - r[1] : 0;
            } while (!__atomic_compare_exchange_n(&mapped, &current, now, true, __ATOMIC_RELAXED, __ATOMIC_RELAXED));
        }""")
replace("svc.c", '(u64)k, now >> 10, (total - used) >> 10);',
        '(u64)k, now >> 10, total > used ? (total - used) >> 10 : 0);')


# Direct loader changes from upstream 0.1.8. Keep the existing BreRun heap
# policy on hosts with a nonzero system resource and the usual direct path.
replace("nx2.h", "void nx2_heap_live(u64 base, u64 host, u64 most);",
        """void nx2_heap_live(u64 base, u64 host, u64 most);
void nx2_heap_pool(u64 mib);
extern int nx2_vam;
u64 nx2_vam_init(u64 base, u64 host, u64 mib);
void *nx2_vam_override(const char *name);
void *nx2_peek_override(const char *name);
void nx2_hooks_install(void);
void nx2_port_hooks(void) __attribute__((weak));""")
replace("loader.c", "    for (unsigned k = 0; k < nx2_module_count; k++) relocate(k);",
        "    for (unsigned k = 0; k < nx2_module_count; k++) relocate(k);\n    nx2_hooks_install();")
replace("main.c", "    nx2_log_start();",
        "    int use_vam_pool = 0;\n    nx2_log_start();")
replace("main.c", "const u64 made_for = (u64)iz_memory.system_kib << 10;",
        "const u64 made_for = (u64)iz_memory.system_kib << 10;\n                    use_vam_pool = !there && made_for;")
replace("main.c", '            FILE *noplt = fopen(NX2_F("noplt"), "rb");',
        """            FILE *vam = fopen(NX2_F("vam"), "rb");
            unsigned pool_mib = 0;
            if (vam) {
                use_vam_pool = fscanf(vam, "%u", &pool_mib) != 1 || pool_mib != 0;
                fclose(vam);
            }
            if (use_vam_pool) nx2_heap_pool(pool_mib);
            FILE *noplt = fopen(NX2_F("noplt"), "rb");""")
replace("gl2.c", "void *nx2_override(const char *name) {",
        """void *nx2_override(const char *name) {
    void *override = nx2_vam_override(name);
    if (!override) override = nx2_peek_override(name);
    if (override) return override;""")
replace("svc.c", "static u64 heap_max, heap_now;",
        """static u64 heap_max, heap_now;
/* Based on Kupie's upstream change for memory queries after initial heap sizing. */
static u32 heap_size_called;""")
replace("svc.c", "void nx2_heap_live(u64 base, u64 host, u64 most) { live_base = base, live_host = host, heap_max = most; }",
        """void nx2_heap_live(u64 base, u64 host, u64 most) {
    live_base = base, live_host = host, heap_max = most;
    __atomic_store_n(&heap_size_called, 0, __ATOMIC_RELEASE);
}

void nx2_heap_pool(u64 mib) {
    if (!mib) mib = 1024;
    mib = (mib + 1) & ~1ull;
    if (!live_base || mib >= heap_max >> 20) {
        nx2_log("[vam] requested pool does not fit the game's heap\\n");
        return;
    }
    const u64 reserved = nx2_vam_init(live_base, live_host, mib);
    live_host += reserved;
    heap_max -= reserved;
    if (reserved) nx2_log("[vam] %u MiB of game heap after reserving the pool\\n", heap_max >> 20);
}""")
replace("svc.c",
        """            r[0] = 0, r[1] = (128ull << 20) + (type == 6 || type == 21 ? heap_max : 0);
            return 1;""",
        """            const bool total = type == 6 || type == 21;
            u64 program = 128ull << 20;
            if (nx2_vam) {
                u64 bytes = 2ull << 20;
                for (unsigned k = 0; k < nx2_module_count; ++k) bytes += nx2_modules[k].end;
                bytes = (bytes + 0xfffff) & ~0xfffffull;
                if (bytes < program) program = bytes;
            }
            const u64 visible_heap = iz_visible_game_heap(live_base ? iz_direct_reported_mib : 0, heap_max);
            const u64 charged_heap = nx2_vam ? heap_now : 0;
            u64 reported = program + (total || charged_heap > visible_heap ? visible_heap : charged_heap);
            /* Keep the original startup answer, and leave the VAM and loose-game paths alone. */
            if (!total && live_base && !nx2_vam && (iz_rom_size(0) || iz_direct_reported_mib) &&
                __atomic_load_n(&heap_size_called, __ATOMIC_ACQUIRE)) {
                u64 kernel_total = 0, kernel_used = 0;
                if (R_SUCCEEDED(svcGetInfo(&kernel_total, type == 7 ? 6 : 21, (Handle)r[2], 0)) &&
                    R_SUCCEEDED(svcGetInfo(&kernel_used, type, (Handle)r[2], 0))) {
                    const u64 available = kernel_total > kernel_used ? kernel_total - kernel_used : 0;
                    reported = program + visible_heap - (available < visible_heap ? available : visible_heap);
                }
            }
            r[0] = 0, r[1] = reported;
            return 1;""")
replace("svc.c", """            if (!rc) heap_now = size;
            r[0] = rc;
            r[1] = live_base + live_host;""",
        """            if (!rc) heap_now = size;
            __atomic_store_n(&heap_size_called, 1, __ATOMIC_RELEASE);
            r[0] = rc;
            r[1] = live_base + live_host;""")

# Allocate the large control-data buffer only when that diagnostic runs.
replace("control.c", "#include <stdio.h>", "#include <stdio.h>\n#include <stdlib.h>")
replace("control.c", """    static union {
        NsApplicationControlData d;
        u8 room[0x4000 + (4u << 20)];
    } all;
#define data all.d""", """    typedef union {
        NsApplicationControlData d;
        u8 room[0x4000 + (4u << 20)];
    } ControlBuffer;
    ControlBuffer *all = aligned_alloc(0x1000, sizeof(ControlBuffer));
    if (!all) {
        nsExit();
        nx2_log("[control] could not allocate the control-data buffer\\n");
        nx2_log_flush();
        return;
    }
#define data all->d""")
control = output / "control.c"
source = control.read_text().replace("sizeof all", "sizeof(ControlBuffer)")
end = source.rindex("    nx2_log_flush();")
control.write_text(source[:end] + "    free(all);\n" + source[end:])

# This build's direct loader uses the game's native graphics. Switch 1
# games follow the LayeredFS compatibility-mode path.
replace("gl2.c", """        return nx2_audio_override(name);
    }
    static const struct {
        const char *name;
        void *fn;
        int host;
    } table[]""", """        return nx2_audio_override(name);
    }
#ifndef NX2_GAME_MB
    static const struct {
        const char *name;
        void *fn;
        int host;
    } table[]""")
replace("gl2.c", "    return nvn ? nvn : nx2_audio_override(name);",
        "    return nvn ? nvn : nx2_audio_override(name);\n#else\n    return NULL;\n#endif")

# Feed the Direct loader's optional memory learner with events already observed by this process.
# The guest's queries, graphics calls, allocation results and thread sampling remain unchanged.
replace("main.c", 'if (fscanf(t, "%llu", &mb) == 1 && mb >= 512) most = mb << 20;',
        '''if (fscanf(t, "%llu", &mb) == 1 && mb >= 512) {
                        most = mb << 20;
                        if (iz_learn_stop()) iz_direct_reported_mib = 0;
                    }''')
replace("svc.c", "            const u64 visible_heap = iz_visible_game_heap(live_base ? iz_direct_reported_mib : 0, heap_max);",
        """            const u64 visible_heap = iz_visible_game_heap(live_base ? iz_direct_reported_mib : 0, heap_max);
            if (total && live_base) iz_learn_report_seen(visible_heap);""")
replace("svc.c", "        const u32 rc = n == 0x2C ? svcMapPhysicalMemory((void *)r[0], r[1]) : svcUnmapPhysicalMemory((void *)r[0], r[1]);",
        """        const u32 rc = n == 0x2C ? svcMapPhysicalMemory((void *)r[0], r[1]) : svcUnmapPhysicalMemory((void *)r[0], r[1]);
        _Static_assert(IZ_MAP_LIMIT == KERNELRESULT(OutOfResource) && IZ_MAP_MEMORY == KERNELRESULT(OutOfMemory),
                       "Check physical memory result codes against the target SDK");
        if (n == 0x2C && (rc || iz_map_pending()))
            iz_map_result(R_VALUE(rc), r[1], armTicksToNs(armGetSystemTick()) / 1000);""")
replace("svc.c", "            const u32 rc = size > heap_max ? 0x10801 : svcSetHeapSize(&at, live_host + size);",
        """            const u32 rc = size > heap_max ? 0x10801 : svcSetHeapSize(&at, live_host + size);
            if (rc == KERNELRESULT(OutOfMemory)) iz_learn_physical_refusal();""")
replace("nvnwatch.c", "static int nogpu;", 'static int nogpu;\n#include "direct_hud.inc"')
replace("nvnwatch.c", '    const int work = !strcmp(name, "nvnQueueSubmitCommands")',
        """    const int panel = iz_game_hud_mode && (!strcmp(name, "nvnWindowBuilderSetTextures") ||
        !strcmp(name, "nvnWindowBuilderSetDevice") || !strcmp(name, "nvnWindowFinalize"));
    const int pace = iz_direct_unlock && (!strcmp(name, "nvnWindowSetPresentInterval") ||
        !strcmp(name, "nvnWindowBuilderSetPresentInterval"));
    const int work = pace || panel || !strcmp(name, "nvnQueueSubmitCommands")""")
replace("nvnwatch.c", "    const u64 r = watched[k].real(a, b, c, d);",
        """    if (iz_game_hud_mode && !nogpu && watched[k].shows) br_observe(watched[k].name,a,b,c);
    if (iz_direct_unlock && (!strcmp(watched[k].name, "nvnWindowSetPresentInterval") ||
        !strcmp(watched[k].name, "nvnWindowBuilderSetPresentInterval"))) b=0;
    const u64 r = watched[k].real(a, b, c, d);
    if (iz_game_hud_mode && !nogpu && !strncmp(watched[k].name,"nvnWindow",9) &&
        (r || strcmp(watched[k].name,"nvnWindowInitialize"))) br_observe(watched[k].name,a,b,c);""")
replace("nvnwatch.c", "    return (void *)entries[k];\n}", """    if (watched[k].shows && !nogpu && !iz_game_nvn_native) iz_learn_present_observable();
    return (void *)entries[k];
}""")
replace("nvnwatch.c", "    mark(k, n, 1, a, b, r);",
        """    if (watched[k].shows && !nogpu) iz_learn_presented();
    mark(k, n, 1, a, b, r);""")
replace("loader.c", "        ThreadContext c;\n        if (R_FAILED(svcSetThreadActivity(watched, ThreadActivity_Paused))) continue;",
        """        iz_learn_poll();
        ThreadContext c;
        if (R_FAILED(svcSetThreadActivity(watched, ThreadActivity_Paused))) continue;""")
replace("loader.c", "        nx2_where(c.pc.x, &m1, &o1), nx2_where(c.lr, &m2, &o2);",
        """        nx2_where(c.pc.x, &m1, &o1), nx2_where(c.lr, &m2, &o2);
        if (RUNNING_ONLY) iz_learn_sample(n, !strcmp(m1, "main"), o1);""")

from tools.direct_saves import add_slot_saves
add_slot_saves(output, False)

from tools.runtime_safety import add_startup_detail
add_startup_detail(output)
from tools.direct_mod_paths import check_mod_paths
check_mod_paths(output)
