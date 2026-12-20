#include "language.h"
#include "../install_layout.h"

#include <switch.h>
#include <kaihen.h>

#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#define LANGUAGE_JOURNAL IZ_SHARED_DATA "/.layered-language"

typedef struct {
    uint64_t original, selected;
} LanguageChange;

int lfs_language_pending(void) {
    struct stat st;
    return stat(LANGUAGE_JOURNAL, &st) == 0 || errno != ENOENT;
}

static Result read_language(u64 *language) {
    Result rc = setInitialize();
    if (R_SUCCEEDED(rc)) {
        rc = setGetLanguageCode(language);
        setExit();
    }
    return rc;
}

static bool available(u64 language) {
    if (R_FAILED(setInitialize())) return false;
    u64 codes[64];
    s32 count = 0;
    const Result rc = setGetAvailableLanguageCodes(&count, codes, sizeof codes / sizeof *codes);
    setExit();
    if (R_FAILED(rc) || count < 0 || count > (s32)(sizeof codes / sizeof *codes)) return false;
    for (s32 i = 0; i < count; ++i) {
        if (codes[i] == language) return true;
    }
    return false;
}

static Result write_language(u64 language) {
    Result rc = setsysInitialize();
    if (R_SUCCEEDED(rc)) {
        rc = setsysSetLanguageCode(language);
        setsysExit();
        if (R_SUCCEEDED(rc)) return rc;
    }
    Service ro, hen;
    rc = kaihenGetRoSession(&ro);
    if (R_FAILED(rc)) return rc;
    rc = kaihenOpenHomebrewSession(&ro, &hen);
    if (R_FAILED(rc)) return rc;
    Handle handle;
    rc = henGetSettingsSession(&hen, &handle);
    serviceClose(&hen);
    if (R_SUCCEEDED(rc)) {
        Service settings;
        serviceCreate(&settings, handle);
        rc = serviceDispatchIn(&settings, 0, language);  // set:sys SetLanguageCode
        serviceClose(&settings);
    }
    return rc;
}

bool iz_layered_language_restore(char *message, size_t size) {
    FILE *file = fopen(LANGUAGE_JOURNAL, "rb");
    if (!file && errno == ENOENT) return true;
    LanguageChange change;
    const bool valid = file && fread(&change, sizeof change, 1, file) == 1 &&
        fgetc(file) == EOF && !ferror(file) && change.original && change.selected;
    if (file) fclose(file);
    u64 current;
    if (valid && R_SUCCEEDED(read_language(&current))) {
        if (current == change.selected &&
            (!available(change.original) || R_FAILED(write_language(change.original)) ||
             R_FAILED(read_language(&current)) || current != change.original)) {
            snprintf(message, size, "Could not restore the console language. Reopen BreRun to retry.");
            return false;
        }
        // Respect a language change made manually while the game ran.
        if (!unlink(LANGUAGE_JOURNAL) || errno == ENOENT) return true;
    }
    snprintf(message, size, "Could not recover the temporary language state on the microSD card.");
    return false;
}

