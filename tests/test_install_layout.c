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
    cfg.save_slot = 8;
    assert(iz_save_library_settings(&cfg) && iz_load_library_settings().save_slot == 8);
}
