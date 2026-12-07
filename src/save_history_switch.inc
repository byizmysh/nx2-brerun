static bool history_keyboard(const char *current, char out[64]) {
    SwkbdConfig keyboard;
    if (R_FAILED(swkbdCreate(&keyboard, 0))) return false;
    swkbdConfigMakePresetDefault(&keyboard);
    swkbdConfigSetHeaderText(&keyboard, "Name this save slot or snapshot");
    swkbdConfigSetInitialText(&keyboard, current);
    swkbdConfigSetStringLenMax(&keyboard, 32);
    Result rc = swkbdShow(&keyboard, out, 64);
    swkbdClose(&keyboard);
    return R_SUCCEEDED(rc);
}

/* Resolve names only for account directories present in the selected slot. */
static void history_profile_names_checked(IzSaveProfiles *profiles, IzSaveContinue run, void *context) {
    if (!profiles->count || (run && !run(context)) || R_FAILED(accountInitialize(AccountServiceType_Application))) return;
    AccountUid users[8];
    s32 count = 0;
    if ((!run || run(context)) && R_SUCCEEDED(accountListAllUsers(users, 8, &count)) && count <= 8) {
        for (s32 i = 0; i < count && (!run || run(context)); ++i) {
            char id[33];
            snprintf(id, sizeof id, "%016llx%016llx", (unsigned long long)users[i].uid[1],
                     (unsigned long long)users[i].uid[0]);
            for (size_t j = 0; j < profiles->count && (!run || run(context)); ++j) {
                IzSaveProfile *p = &profiles->items[j];
                if (strcasecmp(id, p->uid)) continue;
                AccountProfile profile;
                if (R_FAILED(accountGetProfile(&profile, users[i]))) break;
                AccountProfileBase base;
                AccountUserData data;
                if ((!run || run(context)) && R_SUCCEEDED(accountProfileGet(&profile, &data, &base)))
                    snprintf(p->nickname, sizeof p->nickname, "%.*s", (int)sizeof base.nickname, base.nickname);
                accountProfileClose(&profile);
                break;
            }
        }
    }
    accountExit();
}

static void history_profile_names(IzSaveProfiles *profiles) {
    history_profile_names_checked(profiles, NULL, NULL);
}
