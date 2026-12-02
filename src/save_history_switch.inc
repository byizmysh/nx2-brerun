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

/* Read local display names only when the user explicitly opens profile details. */
static void history_profile_names(IzSaveProfiles *profiles) {
    if (!profiles->count || R_FAILED(accountInitialize(AccountServiceType_Application))) return;
    AccountUid users[8];
    s32 count = 0;
    if (R_SUCCEEDED(accountListAllUsers(users, 8, &count)) && count <= 8) {
        for (s32 i = 0; i < count; ++i) {
            char id[33];
            snprintf(id, sizeof id, "%016llx%016llx", (unsigned long long)users[i].uid[1],
                     (unsigned long long)users[i].uid[0]);
            for (size_t j = 0; j < profiles->count; ++j) {
                IzSaveProfile *p = &profiles->items[j];
                if (strcasecmp(id, p->uid)) continue;
                AccountProfile profile;
                if (R_FAILED(accountGetProfile(&profile, users[i]))) break;
                AccountProfileBase base;
                AccountUserData data;
                if (R_SUCCEEDED(accountProfileGet(&profile, &data, &base)))
                    snprintf(p->nickname, sizeof p->nickname, "%.*s", (int)sizeof base.nickname, base.nickname);
                accountProfileClose(&profile);
                break;
            }
        }
    }
    accountExit();
}
