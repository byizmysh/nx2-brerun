// SPDX-License-Identifier: GPL-2.0-or-later
#include "../src/layered/session.h"
#include <assert.h>
#include <stdio.h>

static void check_kind(int kind, bool expected_default) {
    IzLayeredSession session = {0};
    session.metadata.kind = kind;
    session.settings.sdsaves = true;
    for (unsigned archive = 0; archive < 2; ++archive) {
        session.nsz = archive;
        session.settings.standin = IZ_STANDIN_AUTO;
        assert(iz_layered_standin_on(&session) == expected_default);
        assert(iz_layered_card_saves(&session) == expected_default);
        session.settings.standin = IZ_STANDIN_ON;
        assert(iz_layered_card_saves(&session) == (kind != 4));
        session.settings.sdsaves = false;
        assert(!iz_layered_card_saves(&session));
        assert(iz_layered_standin_on(&session) == (kind != 4));
        session.settings.sdsaves = true;
        session.settings.standin = IZ_STANDIN_OFF;
        assert(!iz_layered_card_saves(&session));
        session.screen = IZ_LFS_SETTINGS;
        assert(iz_layered_row_visible(&session, IZ_LAYERED_STANDIN_ROW));
        assert(iz_layered_row_visible(&session, IZ_LAYERED_SAVED_DATA_ROW));
        assert(!iz_layered_row_visible(&session, IZ_LAYERED_SD_ROW));
        assert(!iz_layered_row_visible(&session, IZ_LAYERED_SELF_SLOT_ROW));
        assert(!iz_layered_row_visible(&session, IZ_LAYERED_SLOT_ROW));
        assert(!iz_layered_row_visible(&session, IZ_LAYERED_IMPORT_ROW));
        session.screen = IZ_LFS_SAVED_DATA;
        assert(iz_layered_row_visible(&session, IZ_LAYERED_SD_ROW));
        assert(iz_layered_row_visible(&session, IZ_LAYERED_SLOT_ROW));
        assert(iz_layered_row_visible(&session, IZ_LAYERED_IMPORT_ROW));
        session.settings.self = false;
        assert(!iz_layered_row_visible(&session, IZ_LAYERED_SELF_SLOT_ROW));
        session.settings.self = true;
        assert(iz_layered_row_visible(&session, IZ_LAYERED_SELF_SLOT_ROW));
    }
}

int main(void) {
    check_kind(1, true);   // Switch
    check_kind(2, false);  // Switch 2
    check_kind(3, false);  // Switch 2 Edition, including archived games
    check_kind(4, false);  // 32-bit
    puts("BreRun stand-in defaults, profile overrides, 32-bit lock and SD toggle dependency passed");
}
