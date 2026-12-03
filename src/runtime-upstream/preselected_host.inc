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

static void capture_preselected_user(void) {
    nx2_preselected_reset(1);
    if (iz_requested_profile[0] || iz_requested_profile[1]) {
        nx2_preselected_set(iz_requested_profile[0], iz_requested_profile[1]);
        memset(iz_requested_profile, 0, sizeof iz_requested_profile);
        return;
    }
    const AccountUid *selection = envGetUserIdStorage();
    if (selection && iz_confirm_launch_profile(selection->uid))
        nx2_preselected_set(selection->uid[0], selection->uid[1]);
}
