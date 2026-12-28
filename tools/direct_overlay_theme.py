"""Apply the BreRun palette and navigation to the pinned Direct panel at build time."""

def style_overlay(watch, change):
    def edit(start, body, end=None):
        change(watch, start, body, end)

    edit('#include "nx2.h"', '#include "nx2.h"\n#include "overlay_surface.h"\n#include "overlay_shortcut.h"\n#include "direct_session.h"')
    edit('svcGetInfo(&most, 31, CUR_PROCESS_HANDLE, 0), svcGetInfo(&held, 32, CUR_PROCESS_HANDLE, 0);',
         '''svcGetInfo(&most, 31, CUR_PROCESS_HANDLE, 0), svcGetInfo(&held, 32, CUR_PROCESS_HANDLE, 0);
            br_graphics_observe(most,held);''')
    edit('meters.gmem_used = (u32)(v >> 20);','meters.gmem_used = (u32)(v >> 20); const u64 br_used=v;')
    edit('meters.gmem_most = (u32)(v >> 20);','meters.gmem_most = (u32)(v >> 20); br_graphics_observe(v,br_used);')
    # Keep the existing settings, per-game shortcut overrides
    # and frame pacing. Make the default shortcut match Switch 2 Direct.
    # A running metrics panel does not by itself own the menu shortcut.
    edit('void *input = input_watch(name);','void *input = ov_combos ? input_watch(name) : NULL;')
    edit('const u64 b = ov_buttons();\n    static u64 let_go;', 'const u64 b = ov_combos ? ov_buttons() : 0;\n    static u64 let_go;')
    edit('ov_combos_read("plus+minus/2,l+up+rstick/0");',
         'ov_combos_read("plus+minus/0,l+up+rstick/0");')
    edit('Plus and Minus held two seconds open its menu', 'menu shortcut configured separately')
    edit('Closes this menu. Hold + and - for two seconds', 'Closes this menu. Press + and - together')
    edit('static const u32 C_BACK = RGB(', '''static const u32 C_BACK = RGB(13,20,33), C_ROW = RGB(27,41,64),
                 C_TEXT = RGB(244,247,252), C_DIM = RGB(177,190,209),
                 C_RED = RGB(134,78,43), C_WARN = RGB(234,192,121);
''', 'static u32 mix(')
    edit('const s32 py = (s32)(y * c->s);', 'const s32 py = (s32)(y * c->s + 0.5f);')
    edit('const s32 X = (s32)px + dx;', 'const s32 X = (s32)(px + 0.5f) + dx;')
    edit('const float v = dy / k - 0.5f;', 'const float v = (dy+0.5f) / k - 0.5f;')
    edit('const float u = dx / k - 0.5f;', 'const float u = (dx+0.5f) / k - 0.5f;')
    edit('"Frame rate limit", "Screen refresh rate"', '"Frame limit", "Refresh rate"')
    edit('"FSR 1 (sharper picture)"', '"FSR 1"')
    edit('"Variable refresh (VRR)"', '"Variable refresh"')
    edit('MENU_SHOWN * menu.row_h, bx = menu.rows_x + menu.rows_w + 14;',
         'MENU_SHOWN * menu.row_h - BR_GAP, bx = menu.rows_x + menu.rows_w + BR_GAP;')
    edit('static void frame(Canvas *c,', '', 'static float text_w(')
    edit('RGB(16, 16, 16), C_GRAPH = RGB(44, 44, 44)', 'RGB(19,29,48), C_GRAPH = RGB(41,67,87)')
    edit('0x00101010u;', '0x00301D13u;')
    edit('    return r >= 90 ? RGB(90, 220, 120)', '    return r >= 90 ? RGB(112,219,163) : r >= 60 ? C_WARN : RGB(244,131,133);\n', '\n}\n\n// The processor')
    edit('pct < 60 ? RGB(90, 220, 120) : pct < 85 ? RGB(250, 205, 60) : RGB(250, 95, 85)',
         'pct < 60 ? RGB(112,219,163) : pct < 85 ? C_WARN : RGB(244,131,133)')
    edit('static void disc(Canvas *c,', '''#include "overlay_design.h"
#include "direct_session_panel.h"
static u32 br_ink(Canvas *c,u32 rgb) {
    u32 ink=RGB(rgb>>16,(rgb>>8)&255,rgb&255);
    return !c->pitch && rgb==BR_PANEL ? ink&0xFFFFFFu : ink;
}
static void br_span(void *ctx,int x,int y,int w,int h,u32 rgb) {
    Canvas *c=ctx;
    fill(c,x/c->s,y/c->s,w/c->s,h/c->s,br_ink(c,rgb));
}
static void br_caption(void *ctx,int x,int y,int size,const char *label,u32 ink,u32 bg) {
    Canvas *c=ctx;
    text(c,x/c->s,(y-(size+2)/5)/c->s,size*1.38f/c->s,label,br_ink(c,ink),br_ink(c,bg));
}
static int br_measure(int size,const char *s) { return (int)(text_w(s,size*1.38f)+0.5f); }
static int br_next_panel(int mode,int previous) {
    static const int next[]={1,3,0,2}, prev[]={2,0,3,1};
    if(mode<0 || mode>=4) return previous?2:0;
    return previous?prev[mode]:next[mode];
}
static BrPaint br_paint(Canvas *c) {
    return (BrPaint){c,(int)(1024*c->s+0.5f),0,0,br_span,br_caption,br_measure};
}
''','// ---- the meters:')
    # Keep stored Switch 1 mode IDs, cycle in the same order as Switch 2.
    edit('    nx2_hud_mode = m;', '    nx2_hud_mode = m; if (m>=0 && m<4) nx2_hud_back=0;')
    edit('nx2_hud_set_mode(nx2_hud_mode >= 3 ? 0 : nx2_hud_mode + 1);',
         'nx2_hud_set_mode(br_next_panel(nx2_hud_mode,0));')
    edit('static void hud_draw(void) {', '''static BrStats br_stats(const char *mode) {
    const u32 n=fps.last_figure;
    BrStats s={.timing=br_trace_metrics(),.fps=n,.ms=n?(1000+n/2)/n:0,.classic=1,.mode=mode,.needs_power=nx2_hhboost && nx2_hhboost_state==3,
        .cpu=meters.valid?(int)meters.cpu:-1,.gpu=meters.valid?meters.gpu:-1,
        .memory=meters.ram_used,.used=meters.gmem_used,.limit=meters.gmem_most,
        .width=vis_w,.height=vis_h};
    const u32 end=hist_n, count=end<60?end:60;
    for(u32 j=0;j<count;++j) {
        const u32 i=(end-count+j)%60,k=60-count+j;
        s.history[k]=hist_fps[i];s.cpu_line[k]=hist_cpu[i];s.gpu_line[k]=hist_gpu[i];
    }
    return s;
}
static void hud_draw(void) {
    const unsigned br_notice=panel_items()?br_session_banner():0;''')
    edit('            nx2_hud_set_mode(br_next_panel(nx2_hud_mode,0));',
         '''            if (br_session_banner()) { br_session_dismiss(); hud_draw(); down=now; return; }
            nx2_hud_set_mode(br_next_panel(nx2_hud_mode,0));''')
    edit('static void menu_rows_border(u64 now) {', '', 'static void menu_draw(void) {')
    edit('        menu_rows_border(armGetSystemTick());', '        // Selection is baked into the cached menu image.')
    edit('    // the heading\n    text(c, 64, 28, 32,', '''    const char *page = menu.page == PAGE_PATCHES ? "IPS patches" : menu.page == PAGE_TRIES ? "Experimental" :
        menu.page == PAGE_RES ? "3D resolution" : menu.page == PAGE_FPS ? "Frame rate" :
        menu.page==PAGE_MEASURE ? "Measure 30 s" : menu.page ? "Panel metrics" : br_section==BR_GRAPHICS ? "Graphics" :
        br_section==BR_VIEW ? "Overlay settings" : "In-game menu";
    BrPaint paint=br_paint(c);
    char current_mode[64]={0};
    cat_mode(current_mode);
    BrStats stats=br_stats(current_mode);
    bv_header(&paint,&stats,page,br_sidebar,1);
''', '    // the rows, MENU_SHOWN')
    edit('if (p->want == 2) values[k] = "Some on";', '''if (p->failed) values[k]="Not saved";
            else if (iz_ips_busy(k)) values[k]="Saving...";
            else if (iz_ips_count()) {
                values[k]=iz_ips_live_value(k);
                if (!values[k]) sw[k]=0;
            } else if (p->want == 2) values[k] = "Some on";''')
    # A successful selection can turn a sibling off as well. Redraw once
    # the writer completes, even if the user hasn't moved the cursor.
    edit('if (failed != failed_then) failed_then = failed, menu_draw();',
         '''static unsigned patch_revision;
        const unsigned revision=iz_ips_revision();
        if (failed != failed_then || revision != patch_revision) {
            failed_then=failed;
            patch_revision=revision;
            menu_draw();
        }''')
    edit('"Experimental (unstable)"', '"Experimental"')
    edit('"Performance panel", "Panel settings", "Patches", "Back to the game"',
         '"Performance HUD", "Panel metrics", "IPS patches", "Display mode", "Menu layout", "Opacity", "Graphics", "Position", "Overlay settings", "Measure 30 s", "Resume game"')
    edit('"The console\'s", "Handheld", "Docked"', '"System", "Handheld", "Docked"')
    edit('"Panel mode", "Show: frame rate", "Show: CPU", "Show: GPU", "Show: RAM", "Show: resolution",',
         '"Display mode", "Frame rate", "CPU", "GPU", "Memory", "Resolution",')
    edit('"Show: console mode", "Show: graphs"', '"Console mode", "Graphs"')
    edit('        const float y = menu.row_y0 + i * menu.row_h;', '''        const int chosen=menu.sel==menu.top+i;
        const int warning=(!menu.page && br_section==BR_GRAPHICS && k!=ROWS_MAIN-1) ||
            ((menu.page==PAGE_RES || menu.page==PAGE_FPS || menu.page==PAGE_TRIES) && k<rows-1)
            || label_colour[k]==C_WARN;
        const char *caption=!menu.page && br_section && k==ROWS_MAIN-1?"Back":labels[k];
        bv_row(&paint,br_sidebar,i,caption,values[k],sw[k],chosen,warning,label_colour[k]==C_DIM);
''','    }\n    // (where the list is:')
    edit('    const float ay = menu.row_y0', '''    if (!menu.page && br_section==BR_MAIN && rows<=6) {
        br_session_panel(&paint,&stats,br_session_alert(),rows,br_sidebar);
        br_session_dismiss();
    }
    const int risk=!menu.page && br_section==BR_GRAPHICS && sel!=ROWS_MAIN-1;
    const char *hint=menu.page && menu.sel==rows-1 ? "Return to the previous menu." :
        menu.page==PAGE_PATCHES ? (menu.sel<count && nx2_patches[menu.sel].failed?"Could not save this patch.":"Changes apply at the next launch.") :
        menu.page==PAGE_PANEL ? "Choose what the overlay shows." :
        menu.page==PAGE_TRIES ? "May cause glitches or crashes." :
        menu.page==PAGE_RES ? (try_armed==menu.sel?"Press A again to confirm.":
            br_render_fallback()?"Using game resolution. Try a lower setting.":
            res_waiting()?"Restart to reserve graphics memory.":"Higher settings can reduce frame rate.") :
        menu.page==PAGE_FPS ? (try_armed==menu.sel?"Press A again to confirm.":"High FPS may change game speed.") :
        menu.page ? ab[0] :
        sel==ROW_LIMIT ? "A frame limit can reduce FPS." :
        sel==ROW_REFRESH ? "Requires a compatible display." :
        sel==ROW_TRIES ? "May cause glitches or crashes." :
        sel==ROW_VRR ? "Requires a compatible display." :
        sel==ROW_BOOST ? (real_boost?"CPU boost can slow down the GPU.":"CPU boost is unavailable.") :
        sel==ROW_CORES ? "Some games run best on default cores." :
        sel==ROW_FSR ? "Sharpen the image at extra GPU cost." :
        sel==ROW_COMPAT ? "Restart the game to apply changes." :
        sel==ROW_PANEL_ON ? "Show or hide metrics for this session." :
        sel==ROW_DISPLAY ? "Change the panel during play." :
        sel==ROW_OPACITY ? "Adjust the panel background only." :
        sel==ROW_POSITION ? "Move the panel to another corner." :
        sel==ROW_LAYOUT ? "Change the settings layout." :
        sel==ROW_VIEW ? "Change the view, position and layout." :
        sel==ROW_GRAPHICS ? "Frame rate, display and performance." :
        sel==ROW_PANEL_PAGE ? "Choose individual readings and graphs." :
        sel==ROW_PATCHES ? "Changes apply at the next launch." :
        sel==ROW_MODE ? "Some games read this only at startup." :
        sel==ROWS_MAIN-1 ? (br_section?"Return to the main menu.":"Return to the game.") : ab[0];
    if (!menu.page && sel==ROW_HHBOOST) {
        static const char *const states[]={
            "Handheld only. Requires a charger.", "Active on charger. Watch the heat.",
            "Only applies in handheld mode.", "Waiting for a charger.",
            "Paused until the console cools.", "Stopped. CPU speed dropped.",
            "Unavailable on this system."
        };
        unsigned state=nx2_hhboost_state;
        hint=states[!nx2_hhboost?0:state<7?state:6];
    }
    if(!br_section && restart_waiting() && !menu.page && sel==ROWS_MAIN-1) hint="Restart the game to apply changes.";
    if(!br_sidebar && rows<=8 && (menu.page || risk) && *ab[1])
        bv_text(&paint,BR_MENU_LEFT,584,766,17,ab[1],BR_DIM,BR_BG,0);
    bv_footer(&paint,br_sidebar,hint,risk);
''','}\n\n// A finger on the menu:')
    # Keep logical row IDs for the settings handler and for return from subpages.
    edit('enum { PAGE_MAIN', 'extern int br_sidebar;\nenum { PAGE_MAIN')
    edit('PAGE_RES, PAGE_FPS };', 'PAGE_RES, PAGE_FPS, PAGE_MEASURE };')
    edit('ROWS_MAIN = 14', 'ROWS_MAIN = 21')
    edit('ROW_PANEL_PAGE, ROW_PATCHES };','ROW_PANEL_PAGE, ROW_PATCHES, ROW_DISPLAY, ROW_LAYOUT, ROW_OPACITY, ROW_GRAPHICS, ROW_POSITION, ROW_VIEW, ROW_MEASURE };')
    edit('static int main_there(int row) { return nx2_compat', 'static int main_there(int row) { if (row==ROW_PATCHES && !nx2_patch_count) return 0; return nx2_compat')
    edit('static int main_row(int pos) {', '''static enum { BR_MAIN, BR_GRAPHICS, BR_VIEW } br_section;
static const int br_primary[]={ROW_PANEL_ON,ROW_GRAPHICS,ROW_VIEW,ROW_MEASURE,ROW_PATCHES,ROWS_MAIN-1,-1};
static const int br_view[]={ROW_DISPLAY,ROW_OPACITY,ROW_POSITION,ROW_LAYOUT,ROW_PANEL_PAGE,ROWS_MAIN-1,-1};
static const int br_advanced[]={ROW_LIMIT,ROW_MODE,ROW_VRR,ROW_REFRESH,ROW_FSR,ROW_BOOST,ROW_HHBOOST,ROW_CORES,ROW_COMPAT,ROW_TRIES,ROWS_MAIN-1,-1};
static int main_row(int pos) {
    const int *order=br_section==BR_GRAPHICS?br_advanced:br_section==BR_VIEW?br_view:br_primary;
    for (int k=0;order[k]>=0;k++) if (main_there(order[k]) && !pos--) return order[k];
    return ROWS_MAIN-1;
}
static int main_pos(int row) {
    int pos=0;
    const int *order=br_section==BR_GRAPHICS?br_advanced:br_section==BR_VIEW?br_view:br_primary;
    for (int k=0;order[k]>=0 && order[k]!=row;k++) pos+=main_there(order[k]);
    return pos;
}
static void br_section_back(void) {
    int row=br_section==BR_GRAPHICS?ROW_GRAPHICS:ROW_VIEW;
    br_section=BR_MAIN;
    menu.sel=main_pos(row); menu.top=0;
}
''','static int menu_rows(void)')
    edit('    menu.rows_x = 420, menu.rows_w = W - 420 - 64, menu.row_y0 = 108, menu.row_h = 54;',
         '''    menu.rows_x=bv_left(br_sidebar);
    menu.rows_w=bv_span(br_sidebar);
    menu.row_y0=BR_MENU_TOP; menu.row_h=BR_MENU_STEP;
    if (menu.page==PAGE_MEASURE) {
        const int running=br_measure_running();
        bv_row(&paint,br_sidebar,0,running?"Finish now":"Start","",-1,menu.sel==0,0,0);
        bv_row(&paint,br_sidebar,1,"Back","",-1,menu.sel==1,0,0);
        bv_measure_panel(&paint,br_sidebar,1);
        bv_footer(&paint,br_sidebar,menu.sel?"Return to the main menu.":
            running?"Stop early and keep the readings.":"Resume play and measure for 30 seconds.",0);
        return;
    }''')
    edit('    menu.c.pf = ov_format(w, fps_wins[w].tex[last]);',
         '''    if (br_sidebar && menu.c.w>444*menu.c.s) menu.c.w=(s32)(444*menu.c.s);
    menu.c.pf = ov_format(w, fps_wins[w].tex[last]);''')
    edit('menu.up = big_scale(fps_wins[w].tex[last], v);','menu.up = big_scale(fps_wins[w].tex[last], v);')
    edit('v[0] + (v[2] - mw) / 2, v[1] + (v[3] - mh) / 2','v[0] + (br_sidebar?0:(v[2]-mw)/2), v[1] + (v[3] - mh) / 2')
    edit('tx * (float)vis[2] / 1280 - (vis[2] - w) / 2','tx * (float)vis[2] / 1280 - (br_sidebar?0:(vis[2]-w)/2)')
    edit('    if (y >= 720 - 72) return x >= W - 64', '''    if (x<0 || x>=W || y<0 || y>=720) return 0;
    if (y>=BR_KEYS_Y) {
        const int col=bv_key_hit(br_sidebar,(int)x,(int)y);
        return col==0?HidNpadButton_A:col==1?HidNpadButton_B:col==2?HidNpadButton_Y:0;
    }
''','    if (x < menu.rows_x')
    edit('    menu.sel = row, *redraw = 1;', '''    if (y-menu.row_y0-(row-menu.top)*menu.row_h >= BR_ROW_H) return 0;
    if (menu.sel!=row) try_armed=-1;
    menu.sel = row, *redraw = 1;''')
    edit('"Always on (slower GPU)"', '"On"')
    edit('"Docked speeds in handheld"', '"Docked speeds"')
    edit('        static const char *const hhboosts[7] = ', '''        sw[ROW_HHBOOST] = nx2_hhboost != 0;
''', '        if (nx2_wide_ok)')
    edit('else if (row == ROW_HHBOOST) nx2_hhboost = !nx2_hhboost;',
         'else if (row == ROW_HHBOOST) nx2_hhboost = (pressed & A) ? !nx2_hhboost : !back;')
    edit('"Forced (experimental)"','"Forced"')
    edit('"Solid (not possible)"', '"Solid only"')

    edit('nx2_panel = 1, nx2_hud_alpha = 100;', 'nx2_panel = 1, nx2_hud_alpha = 75;')
    edit('        values[ROW_PANEL_PAGE] = ">";', '''        values[ROW_PANEL_PAGE] = ">";
        values[ROW_DISPLAY]=panel_modes[nx2_hud_mode>=0 && nx2_hud_mode<5 ? nx2_hud_mode : 4];
        values[ROW_GRAPHICS]=values[ROW_VIEW]=">";
        values[ROW_MEASURE]=br_measure_running()?"Paused":br_measure_ready()?"Results":">";
        static const char *const corners[]={"Top left","Top right","Bottom right","Bottom left"};
        values[ROW_POSITION]=corners[br_corner];
        values[ROW_LAYOUT]=br_sidebar?"Sidebar":"Full screen";
        values[ROW_OPACITY]=fps.rb_ok?opac[op]:"Solid only";''')
    edit('        {"Closes this menu. Press + and - together"', '''        {"Choose a preset for the live panel.", "Use Panel metrics to select individual readings."},
        {"Switch between the sidebar and the full menu.", "The game redraws briefly while the layout changes."},
        {"Adjust the panel background only.", "Requires graphics readback support."},
        {"Adjust frame pacing, filters and performance.", "An amber triangle marks experimental settings."},
        {"Choose a screen corner.", "The position applies during this run."},
        {"Change the view, position and layout.", "Choose which readings appear during play."},
        {"Measure 30 seconds of gameplay.", "View the results here."},
        {"Closes this menu. Use the menu shortcut"''')
    edit('static void mode_chosen(void);', '''static void br_opacity(int back) {
    if (!fps.rb_ok) return;
    nx2_hud_alpha=back ? (nx2_hud_alpha<=25?100:nx2_hud_alpha-25)
                       : (nx2_hud_alpha>=100?25:nx2_hud_alpha+25);
}
static void mode_chosen(void);''')
    # Display mode and opacity already live in Overlay settings. Keep the
    # engine's indices for the remaining rows in the metrics submenu.
    edit(': menu.page ? ROWS_PANEL :', ': menu.page==PAGE_MEASURE ? 2 : menu.page ? ROWS_PANEL-2 :')
    edit('const int k = menu.page ? menu.top + i :', 'const int k = menu.page ? menu.top+i+(menu.page==PAGE_PANEL?2:0) :')
    edit('about_panel[menu.sel]', 'about_panel[menu.sel+2]')
    edit('                const int back = (pressed & LEFT) != 0;\n                if (menu.sel == 0) {',
         '                if (menu.sel == 0) ', 'nx2_fps_view = !nx2_fps_view, nx2_hud_mode = 4')
    edit('menu.sel >= 3 && menu.sel <= 8) nx2_show ^= 2 << (menu.sel - 3)', 'menu.sel >= 1 && menu.sel <= 6) nx2_show ^= 2 << (menu.sel - 1)')
    edit('menu.sel == 9) nx2_hud_back = !nx2_hud_back;', 'menu.sel == 7) nx2_hud_back = !nx2_hud_back, nx2_hud_mode = 4;')
    # The game waits here. All exits after menu_open, including failed
    # texture acquisition and sync timeouts, use the same cleanup path.
    edit('    menu_open = 1;', '    br_measure_pause(true);\n    menu_open = 1;')
    edit('    menu_open = 0;', '    menu_open = 0;\n    br_measure_pause(false);')
    edit('page_row = menu.page == PAGE_PATCHES', 'page_row = menu.page==PAGE_MEASURE ? ROW_MEASURE : menu.page == PAGE_PATCHES')
    edit('                } else if (row == ROW_PANEL_PAGE) {', '''                } else if (row==ROW_MEASURE) {
                    if (back) changed=0;
                    else menu.page=PAGE_MEASURE, menu.sel=menu.top=0;
                } else if (row == ROW_PANEL_PAGE) {''')
    edit('            } else if ((pressed & (A | LEFT | RIGHT)) && menu.page == PAGE_PATCHES) {',
         '''            } else if (menu.page==PAGE_MEASURE) {
                if (!(pressed&A)) changed=0;
                else if (menu.sel) menu.page=PAGE_MAIN, menu.sel=main_pos(ROW_MEASURE), menu.top=0;
                else if (br_measure_running()) br_measure_request(false);
                else {
                    br_measure_request(true);
                    closing=1; changed=redraw=0;
                }
            } else if ((pressed & (A | LEFT | RIGHT)) && menu.page == PAGE_PATCHES) {''')
    # A full menu is copied over each presentation texture. Give the game
    # a chance to repaint them before opening with the new dimensions.
    edit('static void menu_run(u64 queue, u64 window, u64 last, Fn4 present) {', '''static int br_initial_layout=-1,br_reopen_row;
static u32 br_frames_left;
static u64 br_menu_window;
static void menu_run(u64 queue, u64 window, u64 last, Fn4 present) {
    if (br_initial_layout<0) br_initial_layout=br_sidebar;
    int next_layout=br_sidebar;''')
    edit('    menu.sel = 0, menu.top = 0, menu.page = 0;', '''    br_section=br_reopen_row?BR_VIEW:BR_MAIN;
    menu.sel=br_reopen_row; menu.top=menu.page=br_reopen_row=0;''')
    edit('            else if (pressed & UP) menu.sel', '''            else if (pressed & HidNpadButton_Y) {
                nx2_hud_set_mode(3); nx2_panel=1; nx2_hud_back=0;
                nx2_hud_alpha=75; nx2_limit=0; br_corner=0;
                if (nx2_mode_forced) { nx2_mode_forced=0; mode_chosen(); }
                br_section=BR_MAIN; menu.page=menu.sel=menu.top=0; try_armed=-1;
                next_layout=br_initial_layout;
                if (next_layout!=br_sidebar) { closing=1; changed=redraw=0; }
            }
            else if (pressed & UP) menu.sel''')
    edit('                else if (row == ROW_REFRESH)', '''                else if (row==ROW_GRAPHICS) {
                    br_section=BR_GRAPHICS; menu.top=menu.sel=0;
                } else if (row==ROW_VIEW) {
                    br_section=BR_VIEW; menu.top=menu.sel=0;
                } else if (row==ROW_POSITION) {
                    br_corner=(br_corner+(back?3:1))%4;
                } else if (row==ROW_LAYOUT) {
                    next_layout=!br_sidebar; closing=1; changed=redraw=0;
                } else if (row==ROW_DISPLAY) {
                    nx2_hud_set_mode(br_next_panel(nx2_hud_mode,back));
                    nx2_panel=1;
                } else if (row==ROW_OPACITY) {
                    br_opacity(back);
                }
                else if (row == ROW_REFRESH)''')
    edit('    fps.since = 0, fps.frames = 0;  // (the time in the menu', '''    if (next_layout!=br_sidebar) {
        extern void iz_overlay_request(unsigned,int);
        iz_overlay_request(0,next_layout);
        br_sidebar=next_layout; br_reopen_row=menu.sel;
        br_frames_left=fps_wins[w].count; br_menu_window=window;
    }
    fps.since = 0, fps.frames = 0;  // (the time in the menu''')
    edit('    if (!fps.want_menu) return;', '''    if (br_frames_left) {
        if (window!=br_menu_window || fps.want_menu) br_frames_left=br_reopen_row=0;
        else if (!--br_frames_left) { fps.want_menu=1; ov_opened_by=0; }
    }
    if (!fps.want_menu) return;''')

    edit('            else if (pressed & (B | PLUS)) closing = 1, changed = 0;',
         '''            else if ((pressed & (B | PLUS)) && br_section) {
                br_section_back();
            } else if (pressed & (B | PLUS)) closing = 1, changed = 0;''')
    edit('} else if (row == ROWS_MAIN - 1 && (pressed & A)) closing = 1;', '''} else if (row == ROWS_MAIN - 1 && (pressed & A)) {
                    if (br_section) br_section_back();
                    else closing=1;
                }''')
    # Keep the initial rotation of the game's buffers entirely game-owned.
    # No sleep or extra frames. Defer the saved interval as well as the HUD.
    edit('static inline int limit_now(void) { return nx2_fps_force', '''static int br_window_starting(void) {
    extern int nx2_compat;
    return nx2_compat && __atomic_load_n(&nx2_shown,__ATOMIC_RELAXED)<=3;
}
static inline int limit_now(void) { return br_window_starting()?0:nx2_fps_force''')
    edit('    if (!fps.state) fps_setup();', '''    if (br_window_starting()) return;
    if (!fps.state) {
        nx2_log("[overlay] starting after %u game frames\\n", (u64)(nx2_shown-1));
        fps_setup();
    }''')
    edit('HUD_BYTES = 0xA0000', 'HUD_BYTES = 0xF0000')
    edit('static u32 hud_src[2][464 * 352];','''_Static_assert(BR_HUD_W*3/2*(BR_HUD_H*3/2)*4+BANDS*256 <= HUD_BYTES, "native HUD staging");
static u32 hud_src[2][HUD_BYTES/sizeof(u32)];''')
    edit('static s32 row_w[HUD_MAX_H];', 'static s32 row_w[BR_HUD_H*3/2];')
    # Scale the same four panel presets from the shared reference picture.
    edit('    if (sc > HUD_MAX_H / H)', '''    if (!note_only && !note && !nx2_hud_back && !fsr_on) {
        if (nx2_hud_mode==0 && !fsr_on) W=BR_FPS_W,H=BR_FPS_H;
        if (nx2_hud_mode==1) W=BR_STRIP_W,H=BR_STRIP_H;
        if (nx2_hud_mode==2) W=BR_HUD_W,H=BR_HUD_FULL_H;
        if (nx2_hud_mode==3) W=BR_HUD_W,H=BR_HUD_GRAPH_H;
    }
    if (br_notice) W=BR_NOTICE_W,H=BR_NOTICE_H;
    // Native transfers use a tightly packed image, not the fixed texture
    // pitch of the high-resolution path. Take one scale snapshot per draw.
    const float up=hud_up;
    if (up>1) sc=1;
    const int max_w=up>1?HUD_MAX_W:BR_STRIP_W*3/2;
    const int max_h=up>1?HUD_MAX_H:BR_HUD_H*3/2;
    if (sc>max_h/H) sc=max_h/H;
    if (sc>max_w/W) sc=max_w/W;
    static u32 scratch[HUD_BYTES/sizeof(u32)];
    Canvas c={.px=scratch,.w=(s32)(W*sc+0.5f),.h=(s32)(H*sc+0.5f),.s=sc};
    if (c.w>max_w || c.h>max_h || c.w*c.h*4+BANDS*256>HUD_BYTES) return;
    if (vis_w>0 && c.w>vis_w-32) c.w=vis_w-32;
''','    if (c.w <= 0 || c.h <= 0) return;')
    edit('    const float up = big_scale(fps_wins[w].tex[index], v);', '''    if (!drawn_items()) return;
    // At 1080p and below never create NVN textures for the HUD. Above
    // 1080p the original driver guard still applies before scaling from 720p.
    const float up=big_scale(fps_wins[w].tex[index],v)>1?v[3]/(float)BR_REF_H:1;
    static int br_route;
    const int route=up>1?2:1;
    if (route!=br_route) {
        br_route=route;
        nx2_log("[overlay] HUD %ux%u: %s, opacity %u\\n",(u64)v[2],(u64)v[3],
                up>1?"scaled texture":"native buffer",(u64)nx2_hud_alpha);
    }''')
    edit('if (!drawn_items() || hb < 0) return;', 'if (hb < 0) return;')
    edit('            if (y1 <= y0 || w <= 0) continue;',
         '            if (y0 < 0 || y0 >= c.h || y1 <= y0 || w <= 0) continue;')
    edit('        hud.boff[b][k] = off;', '''        if (y0<0 || h<=0 || y0+h>c.h || w<=0 || w>c.w || off+(u32)(w*h*4)>HUD_BYTES) return;
        hud.boff[b][k] = off;''')
    edit('    lines = 0, hud_right = 0;\n    if (one_line) {', '''    lines = 0, hud_right = 0;
    if (br_notice) {
        BrPaint paint=br_paint(&c);
        BrStats stats=br_stats("");
        br_session_panel(&paint,&stats,br_notice,0,0);
    } else if (!note && !nx2_hud_back && nx2_hud_mode>=0 && nx2_hud_mode<4 && !fsr_on) {
        BrPaint paint=br_paint(&c);
        char current_mode[64]={0}; cat_mode(current_mode);
        BrStats stats=br_stats(current_mode);
        bv_panel(&paint,&stats,(int)W,(int)H,0);
    } else if (one_line) {''')
    edit('        sig = sig * 31 + y0 * 3 + h * 5 + w * 11;', '        sig = (s32)((u32)sig * 31u + y0 * 3 + h * 5 + w * 11);')
    # Mask corners in the existing blend, once per HUD redraw. The GPU
    # copies a single rectangle even when the panel has rounded corners.
    edit('    if (a8 < 255) {', '''    const int rounded=nb==1 && hud.bw[b][0]==c.w;
    const int blend=fps.rb_ok && (a8<255 || rounded);
    if (blend) {''')
    edit('        for (s32 r = 0; r < c.h; r++)\n            for (s32 x = 0; x < c.w; x++) {',
         '''        for (s32 r=0;r<c.h;++r) {
            const int cut=rounded?br_inset(r,c.h,(int)(14*sc+0.5f)):0;
            for (s32 x=0;x<c.w;++x) {''')
    edit('const u32 k = x < row_w[r] ?', 'const u32 k = x>=cut && x<row_w[r]-cut ?')
    edit('    }\n    hud.trans[b] = a8 < 255;', '        }\n    }\n    hud.trans[b] = blend;')
    edit('return nx2_hud_alpha < 100 && fps.rb_ok && !menu_open && drawn_items();',
         'return fps.rb_ok && !menu_open && drawn_items();')
    edit('        const Result rc2 = threadCreate(&bt,', '        Result rc2 = threadCreate(&bt,')
    edit('        if (R_SUCCEEDED(rc2)) threadStart(&bt);', '''        if (R_SUCCEEDED(rc2)) rc2=threadStart(&bt);
        if (R_FAILED(rc2)) fps.rb_ok=0;''')
    # Never submit the first unblended rectangle while awaiting readback.
    # If the readback thread could not start, use the regular solid path.
    edit('    if (use >= 0) big_put((u64)big.tex[BIG_UPL + use], image, tex, place);\n    else',
         '    if (use >= 0) big_put((u64)big.tex[BIG_UPL + use], image, tex, place);\n    else if (!see)')
    edit('        else\n            for (int k = 0; k < hud.nb[hb] && k < BANDS; k++) {',
         '', '        const u64 h = fps.end(')
    edit('        // or the panel as it is while there is none yet',
         '        // with no upload until the first matching blend is ready')
    edit('        tr.n++;\n        __atomic_store_n(&tr.frame[s]', '''        if (!tr.n) nx2_log("[overlay] first native readback %ux%u on frame %u\\n",(u64)hw,(u64)hh,(u64)nx2_shown);
        tr.n++;
        __atomic_store_n(&tr.frame[s]''')

    # A sidebar shares the full-width menu texture on high-resolution screens.
    edit("    int pf;   // the pixels' layout (px_to)\n} Canvas;", '''    int pf, pitch;
} Canvas;
''')
    edit('    col = px_to(col, c->pf);\n    for (s32 y = y0; y < y1; y++) {', '''    col=px_to(col,c->pf);
    for (s32 y=y0; y<y1; ++y) {
        u32 *row=c->px+(u64)(ov_top_first?y:c->h-1-y)*(c->pitch?c->pitch:c->w);
''','        for (s32 x = x0; x < x1; x++) row[x] = col;')
    for y in ('Y',):
        edit(f'c->px + (u64)(ov_top_first ? {y} : c->h - 1 - {y}) * c->w;',
             f'c->px + (u64)(ov_top_first ? {y} : c->h - 1 - {y}) * (c->pitch?c->pitch:c->w);')
    edit('    const s32 mw = menu.up > 1 ?', '''    menu.c.pitch=menu.up>1?MENU_MAX_W:menu.c.w;
    const s32 mw = menu.up > 1 ?''')

    # The game reads batches independently of menu polling. Mask a chord
    # at the SDK boundary, including the first button and stale samples.
    edit('    if (!input_hides()) {', '''    const int hidden=input_hides();
    const int pad=inputs[k].kind==PAD_ONE || (inputs[k].kind==PAD_MANY && (s32)r>0);
    const int combined=pad && combo_in(*(const u64 *)(a+8));
    if (pad && inputs[k].size==40) {
        static BrChord chords[9];
        const u32 *id=(const u32 *)(inputs[k].kind==PAD_ONE?b:c);
        const u32 port=id?*id:0;
        int n=inputs[k].kind==PAD_ONE?1:(s32)r;
        int standard=0;
        for (int o=0;o<ov_combos;++o) if (ov_combo[o].buttons==BR_CHORD_MASK) standard=1;
        if (standard && (port<8 || port==0x20) && n>0 && n<=17 && (inputs[k].kind==PAD_ONE || n<=(s32)b))
            br_filter_chord(&chords[port==0x20?8:port],(void *)a,n,armTicksToNs(armGetSystemTick())/1000000,hidden||combined);
    }
    if (!hidden && !combined) return r;
    if (combined) combo_held=1;
''','    __atomic_add_fetch(&input_hidden,')
    edit('if (kind == PAD_MANY && (strstr(n, "NpadFullKeyState")', 'if ((kind==PAD_ONE || kind==PAD_MANY) && strstr(n,"RKj") && (strstr(n, "NpadFullKeyState")')
    edit('const u64 ALL = PLUS | MINUS | A | B |', 'const u64 ALL = ov_opened_by | PLUS | MINUS | A | B |')
    edit('            else if (pressed & HidNpadButton_Y) {', '''            else if (ov_opened_by && (b&ov_opened_by)==ov_opened_by) closing=1, changed=0;
            else if (pressed & HidNpadButton_Y) {''')
    edit('            else if ((pressed & (B | PLUS)) && br_section)', '            else if ((pressed & B) && br_section)')
    edit('} else if (pressed & (B | PLUS)) closing = 1, changed = 0;', '} else if (pressed & B) closing = 1, changed = 0;')
    edit('else if ((pressed & (B | PLUS)) && (menu.page == PAGE_RES', 'else if ((pressed & B) && (menu.page == PAGE_RES')
    edit('else if ((pressed & (B | PLUS)) && menu.page)', 'else if ((pressed & B) && menu.page)')

    edit('MENU_SHOWN = 8', 'MENU_SHOWN = 9')
    edit('"Frame rate", "Compact", "Full", "Graphs", "Custom"', '"FPS", "Compact", "Full", "Graphs", "Custom"')
    edit('int nx2_hud_mode = 4, nx2_hud_back;', 'static int br_corner;\nint nx2_hud_mode = 4, nx2_hud_back;')
    edit('    const s32 x = v[0] + m, y =', '''    if (W+2*m>v[2] || H+2*m>v[3]) return;
    const s32 x=v[0]+((br_corner==1 || br_corner==2)?v[2]-m-W:m);
    const s32 y=v[1]+((!!ov_top_first!=(br_corner>=2))?m:v[3]-m-H);
''','    const s32 image[6]')
    edit('    const s32 x = v[0] + 16, y =', '''    const s32 m=br_fraction(16,v[3],BR_REF_H);
    if(hw+2*m>v[2] || hh+2*m>v[3]) return;
    const s32 x=v[0]+((br_corner==1 || br_corner==2)?v[2]-m-hw:m);
    const s32 y=v[1]+((!!ov_top_first!=(br_corner>=2))?m:v[3]-m-hh);
''','    if (hud.trans[hb] && tr_wanted()')
    edit('        if (hb >= 0 && panel_items() && vis_w > 0', '''        if(br_corner==1 || br_corner==2) tx=tx>1280?1281:1280-tx;
        if(br_corner>=2) ty=ty>720?721:720-ty;
        if (hb >= 0 && panel_items() && vis_w > 0''')
