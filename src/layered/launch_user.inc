// SPDX-License-Identifier: GPL-2.0-or-later
// The worker owns the staged files until it has the answer. Only the UI
// thread opens the system applet. A closing menu must never wait for itself.
static uint32_t layered_select_user(void *context, uint64_t uid[2]) {
    LayeredWork *work = &((Browser *)context)->layered_work;
    int state = LFS_USER_IDLE;
    if (!atomic_compare_exchange_strong(&work->user_state, &state, LFS_USER_REQUESTED)) return UINT32_MAX;
    for (unsigned ticks = 0;; ++ticks) {
        state = atomic_load(&work->user_state);
        if (state == LFS_USER_CLOSED) return UINT32_MAX;
        if (state == LFS_USER_DONE) {
            memcpy(uid, work->launch_uid, sizeof work->launch_uid);
            memset(work->launch_uid, 0, sizeof work->launch_uid);
            return work->user_result;
        }
        // Bound the wait for a live UI, never the player's time in the applet.
        if (state == LFS_USER_REQUESTED && ticks >= 1000 &&
            atomic_compare_exchange_strong(&work->user_state, &state, LFS_USER_CLOSED)) return UINT32_MAX;
        svcSleepThread(10000000);
    }
}

static bool layered_user_dialog(Browser *b) {
    LayeredWork *work = &b->layered_work;
    int state = LFS_USER_REQUESTED;
    if (!atomic_compare_exchange_strong(&work->user_state, &state, LFS_USER_OPEN)) return false;
    PselUiSettings picker;
    AccountUid user = {0};
    Result rc = pselUiCreate(&picker, PselUiMode_UserSelector);
    if (R_SUCCEEDED(rc)) {
        picker.settings.is_skip_enabled = false;
        pselUiSetSkipButtonEnabled(&picker, false);
        rc = pselUiShow(&picker, &user);
        b->profile_picker_returned = true;
    }
    work->user_result = rc;
    if (R_SUCCEEDED(rc) && accountUidIsValid(&user)) memcpy(work->launch_uid, user.uid, sizeof user.uid);
    else memset(work->launch_uid, 0, sizeof work->launch_uid);
    atomic_store(&work->user_state, LFS_USER_DONE);
    return true;
}
