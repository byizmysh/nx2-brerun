// Verify the profile without consuming the system's launch parameter.
bool iz_confirm_launch_profile(const uint64_t profile_uid[2]) {
    const AccountUid uid = {{profile_uid[0], profile_uid[1]}};
    if (!accountUidIsValid(&uid)) return false;

    Service account = {0}, profile = {0};
    Result result = smGetService(&account, "acc:u0");
    if (R_FAILED(result)) return false;

    const u64 process_id = 0;
    result = serviceDispatchIn(&account, 140, process_id, .in_send_pid = true);
    if (R_SUCCEEDED(result))
        result = serviceDispatchIn(&account, 5, uid, .out_num_objects = 1, .out_objects = &profile);

    const bool confirmed = R_SUCCEEDED(result) && serviceIsActive(&profile);
    serviceClose(&profile);
    serviceClose(&account);
    return confirmed;
}

bool iz_cached_launch_profile(uint64_t profile[2]) {
    profile[0] = profile[1] = 0;
    const AccountUid *selection = envGetUserIdStorage();
    if (!selection || !iz_confirm_launch_profile(selection->uid)) return false;
    memcpy(profile, selection->uid, sizeof selection->uid);
    return true;
}

static void capture_preselected_user(void) {
    extern void br_activity_select(uint64_t,uint64_t);
    br_activity_select(0,0);
    nx2_preselected_reset(1);
    if (iz_game_startup_account == 0) {
        // The game owns user selection. Consume the donor's launch hint and do
        // not synthesize another one (upstream 84a896b627).
        memset(iz_requested_profile, 0, sizeof iz_requested_profile);
        if (R_SUCCEEDED(accountInitialize(AccountServiceType_Application))) {
            AccountUid unused = {0};
            accountGetPreselectedUser(&unused);
            accountExit();
        }
        return;
    }
    if (iz_requested_profile[0] || iz_requested_profile[1]) {
        nx2_preselected_set(iz_requested_profile[0], iz_requested_profile[1]);
        br_activity_select(iz_requested_profile[0],iz_requested_profile[1]);
        memset(iz_requested_profile, 0, sizeof iz_requested_profile);
        return;
    }
    uint64_t selection[2];
    if (iz_cached_launch_profile(selection)) {
        nx2_preselected_set(selection[0], selection[1]);
        br_activity_select(selection[0],selection[1]);
    }
}
