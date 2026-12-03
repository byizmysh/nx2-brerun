// Check the launcher-provided selection without using accountInitialize(),
// which also attempts to read and consume the applet's launch parameter.
static void capture_preselected_user(void) {
    nx2_preselected_reset(1);
    const AccountUid *selection = envGetUserIdStorage();
    if (!selection || !accountUidIsValid(selection)) return;
    const AccountUid uid = *selection;

    Service account = {0}, profile = {0};
    Result result = smGetService(&account, "acc:u0");
    if (R_FAILED(result)) return;

    const u64 process_id = 0;
    result = serviceDispatchIn(&account, 140, process_id, .in_send_pid = true);
    if (R_SUCCEEDED(result))
        result = serviceDispatchIn(&account, 5, uid, .out_num_objects = 1, .out_objects = &profile);

    if (R_SUCCEEDED(result) && serviceIsActive(&profile))
        nx2_preselected_set(uid.uid[0], uid.uid[1]);
    serviceClose(&profile);
    serviceClose(&account);
}
