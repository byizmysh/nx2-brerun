"""Use the pinned renderer's optional higher presets within BreRun's existing memory cap."""

def configure_render(runtime, change):
    watch = runtime/'nvnwatch.c'
    force = runtime/'nvnforce.h'
    game = runtime/'game.c'
    change(game, 'sizes[5] = {704, 512, 384, 256, 128}', 'sizes[3] = {256, 192, 128}')
    change(game, 'nx2_res_force && nx2_compat && k < 5', 'nx2_res_force && nx2_compat && k < 3')
    change(game, '                if (nx2_res_force)\n                    nx2_log("[force] game.cfg',
           '''                extern int br_render_no_pool;
                br_render_no_pool=nx2_res_force && !nx2_res_storage;
                if (nx2_res_force)
                    nx2_log("[force] game.cfg''')
    change(force, 'int nx2_res_force;', '''#include "direct_render.h"
static int br_refused_height;
int br_render_no_pool;
int nx2_res_force;''')
    change(force, '    while (levels > 1 && (tw > th ? tw : th)',
           '''    if (!br_render_layout_ok(levels,samples)) { t->kind=FT_KEEP; return 0; }
    while (levels > 1 && (tw > th ? tw : th)''')
    change(force, '''        at = (force.used + align - 1) & ~(align - 1);
        if (at + size > nx2_res_storage_size || force.nmem == FORCE_TEXS) {''',
           '''        at = br_render_offset(force.used,size,align,nx2_res_storage_size);
        if (at == UINT64_MAX || force.nmem >= FORCE_TEXS) {''')
    # Both capacity failures and driver refusals use the normal queue-drain
    # and texture unregister path. Never tear down textures mid-draw.
    change(force, '        FSAY(200, "[force] a target of',
           '''        if (force.applied>720) force.full=1;
        FSAY(200, "[force] a target of''')
    change(force, '    if (force.chosen != nx2_res_force) again = 1;',
           r'''    const int refused=br_render_reject(force.chosen,nx2_res_force,force.applied,force.full,br_refused_height);
    if (refused && !br_refused_height)
        nx2_log("[render] %u lines unavailable. Returning to game resolution.\n",(u64)refused);
    if (force.chosen!=nx2_res_force || refused!=br_refused_height) again=1;
    br_refused_height=refused;''')
    change(force, 'force.applied = nx2_res_force == force.native ? 0 : nx2_res_force;',
           'force.applied = br_refused_height || nx2_res_force == force.native ? 0 : nx2_res_force;')
    change(watch, 'return h >= 1440 || res_risky(h);','return h > 720 || res_risky(h);')
    # The original index bounds omitted the last option of both lists.
    for field, page, last in (('try_heights','RES',8),('try_rates','FPS',3)):
        change(watch, f'while (k < {last} && {field}[k]', f'while (k < ROWS_{page} - 1 && {field}[k]')
        change(watch, f'menu.page = PAGE_{page}, menu.sel = k < {last} ? k : 0',
               f'menu.page = PAGE_{page}, menu.sel = k < ROWS_{page} - 1 ? k : 0')
    change(watch,'static int res_waiting(void) { return nx2_res_force && !nx2_res_storage; }',
           '''static int br_render_fallback(void) {
    return nx2_res_force && (br_render_no_pool || br_refused_height==nx2_res_force);
}
static int res_waiting(void) { return nx2_res_force && !nx2_res_storage && !br_render_no_pool; }''')
    change(watch,'if (res_waiting()) e = cat(e, " (restart)");',
           '''if (br_render_fallback()) e=cat(e," (native)");
        else if (res_waiting()) e = cat(e, " (restart)");''')
    change(watch,'else if (v == (res ? nx2_res_force : nx2_fps_force)) values[k] =',
           '''else if (res && br_render_fallback() && !v) values[k]="In use";
            else if (res && br_render_fallback() && v==nx2_res_force) values[k]="Unavailable";
            else if (v == (res ? nx2_res_force : nx2_fps_force)) values[k] =''')
