// SPDX-License-Identifier: GPL-2.0-or-later
#include "../src/layered/bridge.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>

#ifdef TEST_CONFIG_IO
static int fail_after = -1;
static bool fail_close;
extern "C" int __real_fgetc(FILE*);
extern "C" int __wrap_fgetc(FILE* f) {
    if (fail_after == 0) return EOF;
    if (fail_after > 0) --fail_after;
    return __real_fgetc(f);
}
extern "C" int __real_fclose(FILE*);
extern "C" int __wrap_fclose(FILE* f) {
    const int result = __real_fclose(f);
    return fail_close ? EOF : result;
}
#endif

static void put(const std::string& path, const char* text) {
    FILE* file = std::fopen(path.c_str(), "wb");
    assert(file);
    assert(std::fwrite(text, 1, std::strlen(text), file) == std::strlen(text));
    assert(!std::fclose(file));
}

int main(void) {
    char temporary[] = "/tmp/brerun-settings-XXXXXX";
    const char* root = mkdtemp(temporary);
    assert(root);
    const std::string config = std::string(root) + "/layered.cfg";
    const char* legacy = "method=2\nmode=3\ndonor=0100001234567000\nslot=7\nself_slot=3\nwhole=1\nask=1\nself=1\nngc=1\n";
    IzLayeredSettings settings{};
    assert(iz_layered_settings_load(root, &settings)==IZ_CONFIG_MISSING);
    assert(!iz_layered_settings_read(root, &settings));
    assert(settings.sdsaves && settings.standin == IZ_STANDIN_AUTO && settings.slot == 1);
    put(config, legacy);
    assert(iz_layered_settings_read(root, &settings));
    assert(settings.sdsaves && settings.slot == 7 && settings.self_slot == 3);
    assert(!settings.pinned_donor && !settings.slot_selected);
    assert(!settings.gpu_mib);
#ifdef TEST_CONFIG_IO
    put(config,(std::string(legacy)+"sdsaves=0\n").c_str());
    fail_after=std::strlen(legacy);
    assert(iz_layered_settings_load(root,&settings)==IZ_CONFIG_ERROR && settings.slot==1);
    fail_after=-1;
    fail_close=true;
    assert(iz_layered_settings_load(root,&settings)==IZ_CONFIG_ERROR && settings.slot==1);
    fail_close=false;
    assert(iz_layered_settings_load(root,&settings)==IZ_CONFIG_READY && !settings.sdsaves && settings.slot==7);
#endif
    for (const char* invalid : {"sdsaves=2\n", "sdsaves=\n", "sdsaves=1\nsdsaves=0\n",
                                "slot=8\n", "self_slot=0\n", "standin=unknown\n",
                                "slot_selected=1\nslot_selected=0\n", "slot_selected=2\n",
                                "pinned_donor=1\npinned_donor=1\n", "pinned_donor=bad\n"}) {
        put(config, (std::string(legacy) + invalid).c_str());
        assert(!iz_layered_settings_read(root, &settings));
        assert(settings.slot==1 && !settings.self_slot && !settings.donor);
    }
    for (const char* invalid : {"slot=4294967303", "slot=+7", "slot=0", "slot=3x"}) {
        auto text=std::string(legacy);
        text.replace(text.find("slot=7"), 6, invalid);
        put(config,text.c_str());
        assert(!iz_layered_settings_read(root,&settings));
    }
    auto flag=std::string(legacy);
    flag.replace(flag.find("whole=1"),7,"whole=2");
    put(config,flag.c_str());
    assert(!iz_layered_settings_read(root,&settings));
    put(config,(std::string(legacy)+"sdsaves=0\r\nfuture_setting=keep\r\n").c_str());
    assert(iz_layered_settings_read(root,&settings) && !settings.sdsaves && settings.slot==7);
    settings.slot=0;
    assert(!iz_layered_settings_write(root,&settings));
    assert(iz_layered_settings_read(root,&settings) && settings.slot==7);
    for (const char* invalid : {"-1", "+256", "4096", "192x", "999999999999999"}) {
        put(config, (std::string(legacy) + "gpu_mib=" + invalid + "\n").c_str());
        assert(iz_layered_settings_read(root, &settings) && !settings.gpu_mib);
    }
    put(config, (std::string(legacy) + std::string(63,'x') + "gpu_mib=192\n").c_str());
    assert(iz_layered_settings_read(root, &settings) && !settings.gpu_mib);
    settings.gpu_mib = 4095;
    assert(settings.donor == UINT64_C(0x0100001234567000));

    assert(settings.standin == IZ_STANDIN_AUTO);
    settings.standin = IZ_STANDIN_OFF;
    settings.sdsaves = false;
    assert(iz_layered_settings_write(root, &settings));
    settings = {};
    assert(iz_layered_settings_read(root, &settings));
    assert(!settings.sdsaves && settings.standin == IZ_STANDIN_OFF && settings.slot == 7 && settings.gpu_mib == 4095);
    settings.gpu_mib = 4096;
    assert(!iz_layered_settings_write(root, &settings));
    assert(iz_layered_settings_read(root, &settings) && settings.gpu_mib == 4095);
    settings.gpu_mib = 0;
    settings.standin = IZ_STANDIN_ON;
    settings.sdsaves = true;
    assert(iz_layered_settings_write(root, &settings));
    settings = {};
    assert(iz_layered_settings_read(root, &settings));
    assert(settings.sdsaves && settings.standin == IZ_STANDIN_ON);

    // Missing active file recovers the previous complete configuration.
    assert(!rename(config.c_str(), (config + ".previous").c_str()));
    settings = {};
    assert(iz_layered_settings_read(root, &settings));
    assert(settings.sdsaves && settings.slot == 7 && !settings.gpu_mib);

    put(config, "method=2\nmode=3\ndonor=0100001234567000\nslot=0\nself_slot=0\nwhole=1\nask=1\nself=1\nngc=1\nsdsaves=0\n");
    assert(!iz_layered_settings_read(root, &settings));
    assert(settings.sdsaves && settings.standin == IZ_STANDIN_AUTO && settings.slot == 1);
    assert(!unlink(config.c_str()));
    assert(!unlink((config + ".previous").c_str()));
    assert(!rmdir(root));
    std::puts("SD save settings: legacy migration, explicit choice, round-trip and recovery defaults passed");
}
