#include "settings.h"
#include "save_history.h"
#include "install_layout.h"
#include "layered/bridge.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    assert(argc == 2);
    const char *root = strcmp(argv[1], "kai") ? IZ2S_APP_ROOT : KAIHEN_APP_ROOT;
    const uint64_t game = UINT64_C(0x0100111122223000);
    const char *entries[] = {NULL, "sdmc:/switch/nx2-brerun-test/nx2-brerun-test.nro",
        "sdmc:/iz2s/modules/nx2-brerun-test/launcher.nro", "sdmc:/switch/nx2-brerun/nx2-brerun.nro"};
    assert(!strcmp(iz_install_root(),root));
    assert(strstr(IZ_SWITCH_STAGE_ROOT,"nx2-brerun-test/native-switch"));
    for (size_t i=0; i<sizeof entries/sizeof entries[0]; ++i) {
        char dst[512], expected[512], roots[IZ_HISTORY_ROOTS][IZ_HISTORY_PATH];
        size_t count = 0;
        assert(iz_app_data_prepare(entries[i]));
        assert(iz_app_data_path(entries[i],"standin.nso",dst,sizeof dst));
        snprintf(expected,sizeof expected,"%s/standin.nso",root);
        assert(!strcmp(dst,expected));
        assert(iz_save_history_roots(entries[i],game,true,roots,&count) && count>0);
        for (size_t r=0;r<count;++r) assert(strstr(roots[r],"/nx2-brerun-test/"));
        assert(iz_switch1_data_path(entries[i],game,dst,sizeof dst) && strstr(dst,"/nx2-brerun-test/"));
        assert(iz_switch1_save_source(entries[i],game,dst,sizeof dst) && strstr(dst,"/nx2-brerun-test/"));
    }
    IzLibrarySettings cfg = iz_load_library_settings();
    assert(cfg.save_slot != 7);
    assert(cfg.in_game_menu && !cfg.show_hud);
    assert(cfg.overlay_sidebar == !strcmp(argv[1],"kai"));
    cfg.overlay_sidebar = false;
    cfg.save_slot = 8;
    assert(iz_save_library_settings(&cfg) && iz_load_library_settings().save_slot == 8);
    assert(!iz_overlay_sidebar() && !iz_load_library_settings().overlay_sidebar);
    const char *app="sdmc:/switch/nx2-brerun-test/nx2-brerun-test.nro";
    const uint64_t game2=0x0400486024dec000ULL;
    cfg.remember_overlay=true;
    assert(iz_save_library_settings(&cfg) && iz_overlay_remember());
    IzGameSettings prefs=iz_default_game_settings(game2,false);
    prefs.hud=2; prefs.direct_slot=4;
    assert(iz_save_game_settings(app,game2,false,&prefs));
    // A selected preset must not force visibility, including after a
    // remembered layout write or when opening from another launcher.
    assert(!iz_overlay_startup(app,game2).keys);
    for (unsigned k=0; k<BR_KEYS_COUNT; k++) {
        cfg.menu_keys=k;
        assert(iz_save_library_settings(&cfg) && iz_load_library_settings().menu_keys==k);
        assert(iz_overlay_startup(app,game2).keys==k);
    }
    cfg.menu_keys=BR_KEYS_COUNT;
    assert(!iz_save_library_settings(&cfg));
    cfg.menu_keys=0;
    IzOverlayStartup initial=iz_overlay_startup(app,game2);
    assert(initial.menu && !initial.panel && initial.mode==2);
    // A preferences update between reading and starting the overlay must
    // take effect only on the next launch, including the layout and writer.
    assert(initial.remember && initial.sidebar == !strcmp(argv[1],"iz"));  // Second pass inherits the saved sidebar.
    cfg.overlay_sidebar=!initial.sidebar; cfg.remember_overlay=false;
    assert(iz_save_library_settings(&cfg));
    assert(iz_overlay_start(app,game2,2,initial)==initial.sidebar);
    cfg.overlay_sidebar=false; cfg.remember_overlay=true;
    assert(iz_save_library_settings(&cfg));
    iz_overlay_request(3,0);
    iz_overlay_request(4,1);
    assert(iz_game_hud(app,game2)==2);
    assert(iz_overlay_flush()==1 && !iz_overlay_flush());
    assert(iz_game_hud(app,game2)==4 && iz_game_direct_slot(app,game2)==4);
    assert(iz_overlay_start(app,game2,4,iz_overlay_startup(app,game2)));
    assert(!iz_overlay_start(app,game2+0x1000,4,iz_overlay_startup(app,game2+0x1000)));
    cfg.remember_overlay=false;
    assert(iz_save_library_settings(&cfg) && !iz_overlay_remember());
    assert(!iz_overlay_start(app,game2,4,iz_overlay_startup(app,game2)));
    iz_overlay_request(1,0);
    assert(!iz_overlay_flush() && iz_game_hud(app,game2)==4);
    prefs=iz_load_game_settings(app,game2,false);
    assert(!prefs.hud_override && !prefs.menu_override);
    for(unsigned flags=0;flags<4;flags++) {
        cfg.in_game_menu=(flags&1)!=0;
        cfg.show_hud=(flags&2)!=0;
        assert(iz_save_library_settings(&cfg));
        for(unsigned m=0;m<=2;m++) for(unsigned h=0;h<=2;h++) {
            prefs.menu_override=m; prefs.hud_override=h;
            assert(iz_save_game_settings(app,game2,false,&prefs));
            const IzGameSettings saved=iz_load_game_settings(app,game2,false);
            assert(saved.menu_override==m && saved.hud_override==h && saved.direct_slot==4);
            IzOverlayStartup start=iz_overlay_startup(app,game2);
            assert(start.menu==(m?m==1:cfg.in_game_menu));
            assert(start.panel==(h?h==1:cfg.show_hud));
            assert(start.mode==4);
            start=iz_overlay_startup(app,game2+0x1000);
            assert(start.menu==cfg.in_game_menu && start.panel==cfg.show_hud && start.mode==3);
        }
    }
    prefs.menu_override=3;
    assert(!iz_save_game_settings(app,game2,false,&prefs));
    cfg.in_game_menu=true; cfg.show_hud=false;
    assert(iz_save_library_settings(&cfg));
}
