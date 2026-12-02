#include "preparation_space.h"
#include "modimport.h"
#include "modsets.h"
#include "../save_history.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static bool add_bytes(uint64_t *total, uint64_t add) {
    if (add > UINT64_MAX - *total) return false;
    *total += add;
    return true;
}

IzSpaceAmount iz_space_first_kit(uint64_t imported, uint64_t exefs) {
    if (!exefs || exefs >= imported) return (IzSpaceAmount){0};
    /* The Switch importer writes romfs.bin below 4 GiB and numbered parts at
     * or above it. The prepared kit can refer back to a single romfs.bin. */
    return (IzSpaceAmount){imported - exefs < (UINT64_C(4) << 30) ? exefs : imported, IZ_SPACE_ESTIMATE};
}

IzSpaceAmount iz_space_total(const IzPreparationSpace *plan) {
    const IzSpaceAmount items[] = {plan->imported, plan->prepared, plan->mods, plan->saves, plan->temporary};
    IzSpaceAmount total = {.kind = IZ_SPACE_ESTIMATE};
    for (size_t i = 0; i < sizeof items / sizeof items[0]; ++i) {
        if (items[i].kind == IZ_SPACE_UNKNOWN || !add_bytes(&total.bytes, items[i].bytes))
            return (IzSpaceAmount){0};
        if (items[i].kind == IZ_SPACE_LIMIT) total.kind = IZ_SPACE_LIMIT;
    }
    return total;
}

uint64_t iz_space_after_replacement(uint64_t available, uint64_t reclaim) {
    return reclaim > UINT64_MAX - available ? UINT64_MAX : available + reclaim;
}

uint64_t iz_space_shortfall(const IzPreparationSpace *plan, uint64_t step, uint64_t available) {
    const uint64_t step_short = step > available ? step - available : 0;
    if (plan->imported.kind != IZ_SPACE_ESTIMATE || plan->prepared.kind != IZ_SPACE_ESTIMATE) return step_short;
    /* The step overlaps the combined import and prepared files. Compare both
     * needs to the same free space; never count the step or the old kit twice. */
    const uint64_t imported = plan->imported.bytes, prepared = plan->prepared.bytes;
    uint64_t combined_short = 0;
    if (imported > available) {
        combined_short = imported - available;
        if (!add_bytes(&combined_short, prepared)) return UINT64_MAX;
    } else if (prepared > available - imported) {
        combined_short = prepared - (available - imported);
    }
    return combined_short > step_short ? combined_short : step_short;
}

IzSpaceWarning iz_space_warning(const IzPreparationSpace *plan, uint64_t step, uint64_t available, bool known) {
    if (!known) return IZ_SPACE_NO_WARNING;
    if (iz_space_shortfall(plan, step, available)) return IZ_SPACE_SHORT;
    /* A fresh import and its prepared copy coexist when preparation finishes.
     * An optional backup or a mod that can be read in place only warrants a warning. */
    if (plan->total.kind != IZ_SPACE_UNKNOWN && plan->total.bytes > available)
        return IZ_SPACE_MAY_EXCEED;
    return IZ_SPACE_NO_WARNING;
}

IzSpaceAmount iz_space_slot_files(const char *data, unsigned slot) {
    struct stat st;
    char path[512];
    if (!data || !*data || slot < 1 || slot > 9 ||
        snprintf(path, sizeof path, "%s/save-lfs-%u", data, slot) >= (int)sizeof path)
        return (IzSpaceAmount){0};
    if (lstat(path, &st))
        return (IzSpaceAmount){.kind = errno == ENOENT ? IZ_SPACE_ESTIMATE : IZ_SPACE_UNKNOWN};
    IzSaveProfiles profiles = {0};
    if (!iz_save_history_profiles(path, &profiles)) return (IzSpaceAmount){0};
    IzSpaceAmount result = {.kind = IZ_SPACE_ESTIMATE};
    for (size_t i = 0; i < profiles.count; ++i)
        if (!add_bytes(&result.bytes, profiles.items[i].bytes)) { result = (IzSpaceAmount){0}; break; }
    iz_save_profiles_free(&profiles);
    return result;
}

static bool measure_tree(const char *path, bool flat, uint64_t *bytes, unsigned depth) {
    if (depth > 24) return false;
    DIR *dir = opendir(path);
    if (!dir) return false;
    bool ok = true;
    while (ok) {
        errno = 0;
        const struct dirent *entry = readdir(dir);
        if (!entry) { ok = errno == 0; break; }
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..") ||
            (flat && iz_modset_flat_metadata(entry->d_name))) continue;
        char child[512];
        struct stat st;
        if (snprintf(child, sizeof child, "%s/%s", path, entry->d_name) >= (int)sizeof child || lstat(child, &st)) ok = false;
        else if (S_ISDIR(st.st_mode)) ok = measure_tree(child, false, bytes, depth + 1);
        else ok = S_ISREG(st.st_mode) && st.st_size >= 0 && add_bytes(bytes, (uint64_t)st.st_size);
    }
    return !closedir(dir) && ok;
}

static bool measure_mod(void *context, const char *path, bool flat) {
    return measure_tree(path, flat, context, 0);
}

IzSpaceAmount iz_space_mod_files(const char *data, bool skip) {
    IzSpaceAmount result = {.kind = IZ_SPACE_ESTIMATE};
    if (skip) return result;
    char fallback[512], patches[512], pending[512], error[128];
    if (!data || !*data || snprintf(fallback, sizeof fallback, "%s/mods", data) >= (int)sizeof fallback ||
        snprintf(patches, sizeof patches, "%s/exefs_patches", data) >= (int)sizeof patches ||
        snprintf(pending, sizeof pending, "%s%s", data, IZ_MODIMPORT_WORK) >= (int)sizeof pending)
        return (IzSpaceAmount){0};
    struct stat st;
    /* A pending import may restore a different pack before launch. */
    if (!lstat(pending, &st) || errno != ENOENT) return (IzSpaceAmount){0};
    const int enabled = iz_modsets_enabled(data);
    if (enabled < 0) return (IzSpaceAmount){0};
    if (!enabled) {
        if (lstat(fallback, &st)) {
            if (errno != ENOENT) return (IzSpaceAmount){0};
            fallback[0] = 0;
        } else if (!S_ISDIR(st.st_mode)) return (IzSpaceAmount){0};
    }
    if (iz_modsets_inspect_roots(data, fallback, measure_mod, &result.bytes, error, sizeof error) < 0)
        return (IzSpaceAmount){0};
    if (!lstat(patches, &st)) {
        if (!S_ISDIR(st.st_mode) || !measure_tree(patches, false, &result.bytes, 0)) return (IzSpaceAmount){0};
    } else if (errno != ENOENT) return (IzSpaceAmount){0};
    /* A later pack can overwrite a path, and external RomFS paths can avoid
     * a copy altogether. This sum is a ceiling for user resource payloads. */
    if (result.bytes) result.kind = IZ_SPACE_LIMIT;
    return result;
}
