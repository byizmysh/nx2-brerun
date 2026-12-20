// SPDX-License-Identifier: GPL-2.0-only
// nn::oe::GetDesiredLanguage returns an eight-byte LanguageCode by value.
// The engine resolves the language before binding the game's SDK imports.
static uint64_t br_desired_language(void) {
    static unsigned reported;
    if (!__atomic_exchange_n(&reported, 1, __ATOMIC_RELAXED))
        nx2_log("[lang] GetDesiredLanguage returned %s\n", nx2_game_language);
    uint64_t code = 0;
    for (unsigned i = 0; i < sizeof nx2_game_language; ++i)
        code |= (uint64_t)(unsigned char)nx2_game_language[i] << (8 * i);
    return code;
}

static void *br_language_binding(const char *name) {
    if (nx2_game_language[0] && !strcmp(name, "_ZN2nn2oe18GetDesiredLanguageEv"))
        return (void *)br_desired_language;
    return NULL;
}
