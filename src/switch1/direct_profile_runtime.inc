// SPDX-License-Identifier: GPL-2.0-only
#include "direct_profile.h"

// Runs in the Direct component after it has read the actual game's NACP.
// Never substitute the launcher's cached account or the first local user.
static bool br_capture_profile(int argc, char **argv) {
    extern void br_activity_select(uint64_t,uint64_t);
    br_activity_select(0,0);
    AccountUid selected = {0};
    if (!br_read_profile(argc,argv,selected.uid)) return false;
    const bool own = nx2_game_startup_user_account == 0 ||
        (nx2_game_startup_user_account < 0 && !accountUidIsValid(&selected));
    if (!own && !accountUidIsValid(&selected)) return false;
    if (R_FAILED(accountInitialize(AccountServiceType_Application))) return false;
    AccountUid unused = {0};
    accountGetPreselectedUser(&unused);
    if (!own) {
        AccountProfile profile = {0};
        Result rc = accountGetProfile(&profile,selected);
        if (R_SUCCEEDED(rc)) accountProfileClose(&profile);
        accountExit();
        if (R_FAILED(rc)) return false;
        nx2_preselected_set(selected.uid[0],selected.uid[1]);
        br_activity_select(selected.uid[0],selected.uid[1]);
        nx2_log("[applet] Switch 1 Direct: verified profile from the system user selector\n");
    } else {
        accountExit();
        nx2_log("[applet] Switch 1 Direct: game handles user selection\n");
    }
    return true;
}
