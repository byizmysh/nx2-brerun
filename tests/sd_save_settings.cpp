// SPDX-License-Identifier: GPL-2.0-or-later
#include "../src/layered/bridge.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>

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
    assert(!iz_layered_settings_read(root, &settings));
    assert(settings.sdsaves && settings.standin == IZ_STANDIN_AUTO && settings.slot == 1);
    put(config, legacy);
    assert(iz_layered_settings_read(root, &settings));
    assert(settings.sdsaves && settings.slot == 7 && settings.self_slot == 3);
    assert(!settings.gpu_mib);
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
