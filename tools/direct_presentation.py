"""Apply BreRun's overlay lifetime and queue rules to the pinned renderer."""


def stage_presentation(runtime, media, change):
    watch = runtime/'nvnwatch.c'

    def edit(old, new, end=None):
        change(watch, old, new, end)

    edit('static void fps_window_made(u64 window, u64 builder);',
         '''static void fps_window_made(u64 window, u64 builder);
static void br_window_closed(u64 window);
static void br_queue_seen(u64 queue, u64 builder);''')
    edit('!strcmp(name, "nvnWindowAcquireTexture") || made;',
         '''!strcmp(name, "nvnWindowAcquireTexture") ||
                     (nx2_overlay && (!strcmp(name, "nvnWindowFinalize") || !strcmp(name, "nvnQueueFinalize"))) || made;''')
    edit('fps_window_made(a, b);', '''fps_window_made(a, b);
    if (nx2_overlay && (r & 255) && !strcmp(watched[k].name, "nvnQueueInitialize")) br_queue_seen(a,b);
    if (nx2_overlay && !strcmp(watched[k].name, "nvnQueueFinalize")) br_queue_seen(a,0);
    if (nx2_overlay && !strcmp(watched[k].name, "nvnWindowFinalize")) br_window_closed(a);''')

    edit('static struct {\n    u64 builder, window;', f'#include "{media}/direct_windows.inc"\n',
         'static int res_window(u64 texture) {')
    edit('    if (n && n <= 8 && t) {', '    br_remember_textures(b,n,(const u64 *)t);\n',
         '    return real_set_textures(')
    edit('static void fps_window_made(u64 window, u64 builder) {', '', '// The pool: lists of commands')
    edit('#include "nvnfsr.h"', '''#include "nvnfsr.h"
static void br_reset_window(unsigned slot, u64 window) {
    memset(fps.hud_handle[slot],0,sizeof fps.hud_handle[slot]);
    memset(fps.hud_at[slot],0,sizeof fps.hud_at[slot]);
    fps.interval_now = -1;
    fsr.full[slot] = 0;
    for (unsigned k=0; k<4; ++k) if (crops[k].window == window) {
        memmove(crops+k,crops+k+1,(3-k)*sizeof *crops);
        memset(crops+3,0,sizeof *crops);
        break;
    }
}''')

    edit('        nx2_log("[overlay] the window\'s texture format',
         '''        static unsigned format_notices;
        if (format_notices < 4) ++format_notices, nx2_log("[overlay] the window's texture format''')
    # A page-aligned tail, outside all NVN memory pools. No game-time malloc.
    change(runtime/'nx2.h', '#define NX2_OVERLAY_POOL 0xFA9000',
           '#define NX2_OVERLAY_POOL (0xFA9000 + (512 << 10))')
    edit('int nx2_vrr;  // variable refresh', f'#include "{media}/direct_present.inc"\nint nx2_vrr;  // variable refresh')
    edit('queue != fps.gpu_queue || fps.gstarted', 'queue != fps.gpu_queue || br_restricted(queue) || fps.gstarted')
    edit('    if (fps.state != 1 || index >= 8) return;\n    force_tick(queue);',
         '''    if (fps.state != 1 || index >= 8 || !br_can_present(queue)) {
        __atomic_store_n(&br_present_tick,0,__ATOMIC_RELEASE);
        return;
    }
    const int graphics = !br_restricted(queue);
    if (graphics) force_tick(queue);''')
    edit('if (w < fps_wins_count && index < fps_wins[w].count) fsr_picture(',
         'if (graphics && w < fps_wins_count && index < fps_wins[w].count) fsr_picture(')
    edit('    gpu_frame_ends(queue);', '    if (graphics) gpu_frame_ends(queue);')
    edit('        if (h) fps.submit(queue, 1, (u64)&h, 0, 0, 0);', '        br_copy(queue,h);')
    edit('    fps.submit(queue, 1, (u64)&h, 0, 0, 0);\n    if (see)', '    br_copy(queue,h);\n    if (see)')
    edit('        fps.submit(queue, 1, (u64)&h, 0, 0, 0);', '        br_copy(queue,h);')
    edit('    fps.submit(queue, 1, (u64)&fps.hud_handle[w][index][hb], 0, 0, 0);',
         '    br_copy(queue,fps.hud_handle[w][index][hb]);')

    # Never suppress the opening chord before we can actually draw a menu.
    edit('    if (!a) return r;\n    const int hidden=input_hides();',
         '''    if (!a || !br_can_capture(menu_open,armGetSystemTick(),armGetSystemTickFreq())) return r;
    const int hidden=input_hides();''')
    edit('    if (pf == OV_NO_FORMAT) return;\n    if (!drawn_items()) return;',
         '''    if (pf == OV_NO_FORMAT) return;
    __atomic_store_n(&br_present_tick,now,__ATOMIC_RELEASE);
    if (!drawn_items()) return;''')
    edit('    if (br_frames_left) {', '''    if (!br_can_capture(0,armGetSystemTick(),armGetSystemTickFreq())) {
        fps.want_menu = combo_held = br_frames_left = 0;
        return;
    }
    if (br_frames_left) {''')


def stage_adaptive(runtime, media, change):
    watch = runtime/'nvnwatch.c'
    def edit(old, new):
        change(watch, old, new)
    edit('static void gpu_read(u32 s) {', f'''#include "{media}/adaptive_fsr.h"
extern int nx2_fsr;
static BrFsrBudget br_budget;
static u64 br_busy_ns;
static void gpu_read(u32 s) {{''')
    edit('            __atomic_add_fetch(&nx2_gpu_busy_ns, b - a, __ATOMIC_RELAXED);',
         '''            if (nx2_fsr==3) __atomic_store_n(&br_busy_ns,b-a,__ATOMIC_RELAXED);
            __atomic_add_fetch(&nx2_gpu_busy_ns, b - a, __ATOMIC_RELAXED);''')
    edit('|| !nx2_panel || !(nx2_show & 4)) return;',
         '|| (nx2_fsr!=3 && (!nx2_panel || !(nx2_show & 4)))) return;')
    edit('    if (graphics && w < fps_wins_count && index < fps_wins[w].count) fsr_picture(',
         '''    if (graphics) br_observe_limit(limit);
    if (nx2_fsr==3 && graphics && fps.gpu_on && queue==fps.gpu_queue && fsr_available())
        br_fsr_frame(&br_budget,pace_most(limit_now(),game_interval,screen_hz),
                     __atomic_exchange_n(&br_busy_ns,0,__ATOMIC_RELAXED));
    else if (br_budget.target) br_budget=(BrFsrBudget){0};
    if (graphics && w < fps_wins_count && index < fps_wins[w].count) fsr_picture(''')
    edit('    if (graphics) gpu_frame_ends(queue);',
         '''    if (graphics) {
        const int ready=w<2 && w<fps_wins_count && index<fps_wins[w].count && fsr_available();
        unsigned state=br_filter_status(&br_budget,nx2_fsr,ready,ready && fsr.on,ready && fsr.full[w]);
        if (nx2_fsr==3 && !br_budget.missed) state|=br_budget.load<<8;
        __atomic_store_n(&br_run_filter,state,__ATOMIC_RELAXED);
        gpu_frame_ends(queue);
    }''')
    # Use the engine's existing restore path for the game's original crop.
    # Keep the requested mode stable in the settings writer throughout.
    change(runtime/'nvnfsr.h','    if (!nx2_fsr && !fsr.full[w]) return;',
           '''    const int enable=nx2_fsr==3 ? br_budget.on : nx2_fsr;
    if (!enable && !fsr.full[w]) return;''')
    change(runtime/'nvnfsr.h','    if (!nx2_fsr) {','    if (!enable) {')
    change(runtime/'game.c','nx2_fsr = !strcmp(said, "on") ? 1 :',
           'nx2_fsr = !strcmp(said, "adaptive") ? 3 : !strcmp(said, "on") ? 1 :')
    change(runtime/'keep.c','strcpy(v[FSR], nx2_fsr == 2 ?', 'strcpy(v[FSR], nx2_fsr == 3 ? "adaptive" : nx2_fsr == 2 ?')
    edit('fsr_available() ? fsrs[nx2_fsr % 3] : "Not available"',
         '''!fsr_available() ? "Not available" : nx2_fsr!=3 ? fsrs[nx2_fsr % 3] :
            fsr.on ? "Auto / FSR 1" : !fps.gpu_on || !br_budget.target ? "Auto / no timer" :
            br_budget.hold ? "Auto / cooling" : br_budget.cheap ? "Auto / testing" : "Auto / native"''')
    edit('nx2_fsr = (nx2_fsr + (back ? 2 : 1)) % 3;',
         'nx2_fsr = (nx2_fsr + (back ? 3 : 1)) % 4;')


def stage_display_profiles(runtime,change):
    # Observe only successful, physical mode replies already read by the game.
    # Do not infer docking from the game's internal resolution or forced mode.
    change(runtime/'svc.c','        if (o[16] <= 1) handheld = !o[16];',
           '''        if (o[16] <= 1) {
            extern void br_display_changed(unsigned);
            handheld = !o[16];
            br_display_changed(o[16]);
        }''')
    watch=runtime/'nvnwatch.c'
    change(watch,'int nx2_limit, nx2_refresh, nx2_fps_force;',
           '''int nx2_limit, nx2_refresh, nx2_fps_force;
extern int br_screen_limit(int normal);''')
    change(watch,'br_window_starting()?0:nx2_fps_force ? nx2_fps_force : nx2_limit;',
           'br_window_starting()?0:nx2_fps_force ? nx2_fps_force : br_screen_limit(nx2_limit);')
    # A display/cable cap must never trigger a refresh request. Preserve the
    # independent manual settings and reuse the engine's read-only check at 40.
    change(watch,'    const int hz_wanted = pace_hz_wanted(limit, nx2_compat ? nx2_refresh : 0);',
           '    const int hz_wanted = pace_hz_wanted(nx2_fps_force ? nx2_fps_force : nx2_limit, nx2_compat ? nx2_refresh : 0);')
    change(watch,'    if (fps.recheck_at && now >= fps.recheck_at) {',
           '    if ((fps.recheck_at || (nx2_vi2_session && limit==40)) && now >= fps.recheck_at) {')
    change(watch,'fps.recheck_at = hz_wanted ? now + 2 * freq : 0;',
           'fps.recheck_at = (hz_wanted || limit==40) ? now + 2 * freq : 0;')
    change(watch,'        values[ROW_LIMIT] = nx2_fps_force ? "Forced" :',
           '''        const int display_limit=br_screen_limit(0);
        values[ROW_LIMIT] = nx2_fps_force ? "Forced" :
            display_limit==30 ? "30 / display" : display_limit==40 ? "40 / display" :
            display_limit==60 ? "60 / display" : display_limit==120 ? "120 / display" :''')
    change(watch,'if (row == ROW_LIMIT) nx2_limit = pace_limit_next(nx2_limit, back);',
           'if (row == ROW_LIMIT) { if (!br_screen_limit(0)) nx2_limit = pace_limit_next(nx2_limit, back); }')
    change(watch,'sel==ROW_LIMIT ? "A frame limit can reduce FPS." :',
           '''sel==ROW_LIMIT && br_screen_limit(0) ? "Set by the handheld or docked limit in BreRun." :
        sel==ROW_LIMIT ? "A frame limit can reduce FPS." :''')
