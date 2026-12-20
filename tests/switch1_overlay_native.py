"""Host regression for startup and native HUD transfers in the pinned Switch 1 renderer."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / 'tools'))
from direct_overlay_theme import style_overlay
from direct_render import configure_render


def source(variable, version, digest, member):
    component = variable.split('_')[1].lower()
    archive = json.loads((root/'tools/runtime-sources.json').read_text())[component]['archive']
    assert archive.endswith('-'+version)
    cache = Path.home()/'.cache/nx2-brerun'/(archive+'.tar.gz')
    path = Path(os.environ.get(variable, cache))
    assert hashlib.sha256(path.read_bytes()).hexdigest() == digest
    with tarfile.open(path) as tar:
        return tar.extractfile(f'{archive}/loader/runtime/{member}').read().decode()


def replace(file, anchor, body, end=None):
    text = file.read_text()
    assert text.count(anchor) == 1, anchor
    start = text.index(anchor)
    stop = text.index(end, start) if end else start + len(anchor)
    file.write_text(text[:start] + body + text[stop:])


def section(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i)]


with tempfile.TemporaryDirectory() as work:
    watch = Path(work)/'nvnwatch.c'
    watch.write_text(source('NXBR_GRAPHICS_SOURCE', '0.8.2',
        '7bf0ad000f72e3c77b017116b727783de8a066ffa9a9bb0d0a62b76d8871fd98', 'nvnwatch.c'))
    big = source('NXBR_GAME_SOURCE', '0.8.0',
        'd3ff9936b99f0f2dbffe307c4a5d38e4ba83ebd54589159228b5fd149bdab0da', 'nvnbig.h')
    for member in ("game.c","nvnforce.h"):
        (Path(work)/member).write_text(source("NXBR_GRAPHICS_SOURCE","0.8.2",
            "7bf0ad000f72e3c77b017116b727783de8a066ffa9a9bb0d0a62b76d8871fd98",member))
    configure_render(Path(work),replace)
    style_overlay(watch, replace)
    text = watch.read_text()
    # Run the actual size selection, window guard and alpha mask against
    # a fake driver. A 1080p window must never call the texture builder.
    test = r'''
#include <assert.h>
#include <stddef.h>
#include "overlay_surface.h"
#include "overlay_design.h"
#include "switch1/direct_session_panel.h"
typedef uint32_t u32;
typedef uint64_t u64;
typedef int32_t s32;
int nx2_compat=1, nx2_limit=1, nx2_fps_force, nx2_hud_mode, vis_w;
u32 nx2_shown;
static int textures, enabled=1, setups, nx2_hud_alpha=75;
static int big_ready(u64 texture) { assert(texture==0x38); textures++; return 1; }
static int drawn_items(void) { return enabled; }
static struct { u64 tex[1]; } fps_wins[] = {{{0x38}}};
static struct { int state,rb_ok; } fps={0,1};
static void fps_setup(void) { setups++; fps.state=1; }
#define nx2_log(...) ((void)0)
'''
    test += section(text, 'enum { MENU_MAX_W', '// (the see-through panel:')
    test = test.replace('enum { MENU_MAX_W', 'enum { OV_MENU_AT=262144 };\nenum { MENU_MAX_W')
    test += section(text, 'static int br_window_starting', 'static int game_interval')
    test += section(big, 'static float big_scale', 'static s32 big_px')
    test += 'static float selected_scale; static void frame(s32 *v) { int w=0,index=0;\n'
    test += section(text, '    if (br_window_starting()) return;', '    if (fps.state != 1 || index >= 8)')
    test += section(text, '    if (!drawn_items()) return;\n    // At 1080p', '    if (pf != ov_pf')
    test += '''    selected_scale=up;
}
static float hud_up;
enum { BANDS=16 };
typedef struct { u32 *px; s32 w,h; float s; } Canvas;
static void panel(int width, int height,int br_notice) {
    int note_only=0,note=0,fsr_on=0,nx2_hud_back=0;
    float W=300,H=16,sc=height/720.0f;
    vis_w=width;
'''
    test += section(text, '    if (!note_only && !note && !nx2_hud_back', '    fill(&c, 0, 0, W, H, C_HUD0);')
    test += '''
    assert(c.w*c.h*4<=HUD_BYTES);
    int w[]={124,448,300,300}, h[]={56,54,352,256};
    assert(c.w==br_fraction(br_notice?BR_NOTICE_W:w[nx2_hud_mode],height,720));
    assert(c.h==br_fraction(br_notice?BR_NOTICE_H:h[nx2_hud_mode],height,720));
    int nb=1,b=0,row_w[528];
    struct { int bw[2][1], trans[2]; } hud={0};
    hud.bw[0][0]=c.w;
    for(int y=0;y<c.h;y++) row_w[y]=c.w;
    static u32 hud_src[2][HUD_BYTES/sizeof(u32)];
'''
    test += section(text, '    const u32 a8 = nx2_hud_alpha', '    hud.nb[b] = nb')
    test += '''
    assert(hud.trans[0]==fps.rb_ok);
    if(fps.rb_ok) {
        assert((hud_src[0][0]>>24)==255);
        assert((hud_src[0][c.w*c.h-1]>>24)==255);
        assert((hud_src[0][c.w/2]>>24)==255-nx2_hud_alpha*255/100);
    }
}
int main(void) {
    int v[]={0,0,1920,1080};
    for(nx2_shown=1;nx2_shown<=3;nx2_shown++) {
        frame(v);
        assert(!setups && !limit_now() && !textures);
    }
    frame(v);
    assert(setups==1 && selected_scale==1 && limit_now()==1 && !textures);
    for(int h=720;h<=1080;h+=90) {
        v[2]=h*16/9; v[3]=h;
        frame(v); assert(selected_scale==1 && !textures);
        hud_up=selected_scale;
        for(nx2_hud_mode=0;nx2_hud_mode<4;nx2_hud_mode++)
            for(nx2_hud_alpha=25;nx2_hud_alpha<=100;nx2_hud_alpha+=25)
                for(fps.rb_ok=0;fps.rb_ok<=1;fps.rb_ok++)
                    for(int issue=0;issue<=BR_POOL_REFUSED;issue++) panel(v[2],v[3],issue);
    }
    v[2]=3840; v[3]=2160;
    enabled=0; frame(v); assert(!textures);
    enabled=1; frame(v); assert(textures==1 && selected_scale==3);
}
'''
    binary = Path(work)/'panel'
    subprocess.run(['cc', '-std=c11', '-O1', '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all', '-I'+str(root/'src'), '-x', 'c',
                    '-', '-o', binary], input=test, text=True, check=True)
    subprocess.run([binary], check=True)
    print('PASS Switch 1 startup, 480 native panel and warning cases, corner mask, readback fallback and 4K gating')

    force = (Path(work)/'nvnforce.h').read_text()
    fragment = section(force, 'static void force_tick(', 'static void force_shown(')
    fragment += section(text, 'static int br_render_fallback(', 'static int restart_waiting(')
    fragment += section(text, 'static const s16 try_heights[', 'enum { ROWS_MAIN =')
    fragment += "static void choose(int res) {\n"
    fragment += section(text,"                    const int v = res ? try_heights[menu.sel]",'                }\n            } else if (menu.page == PAGE_TRIES')
    fragment += "\n}\n"
    fragment += 'static void open_choice(int choice) { int k=0; menu.sel=choice;\n'
    fragment += section(text, '                if (menu.sel == TRY_RES) {', ' else menu.page = 0, menu.sel = main_pos(ROW_TRIES)')
    fragment += '\n}\n'
    (Path(work)/'render_runtime.inc').write_text(fragment)
    exe=Path(work)/'render-boundary'
    subprocess.run(['cc','-std=gnu11','-O1','-g','-no-pie','-Wall','-Werror',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all','-I'+work,
                    '-I'+str(root/'src'),root/'tests/direct_render_fallback.c','-o',exe],check=True)
    subprocess.run([exe],check=True,timeout=10)
