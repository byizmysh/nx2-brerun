#include "archive_inventory.h"
#include "switch_archive.h"
#include <string.h>
#include <strings.h>

size_t iz_content_inventory_collect(const IzLibraryEntry *entries, size_t count, size_t *indices, size_t capacity) {
    size_t written = 0;
    for (size_t i = 0; i < count && written < capacity; ++i) {
        const IzLibraryEntry *e = &entries[i];
        if (e->incomplete || (e->switch1 && (iz_library_update_file(e->name) || iz_library_addon_file(e->name)))) continue;
        if (e->switch1 || (e->title_id && (e->nup ? e->nup_addons == NUP_ADDONS_PRESENT :
                                         e->loose || e->archive || e->layered_only)))
            indices[written++] = i;
    }
    return written;
}

size_t iz_archive_inventory_collect(const IzLibraryEntry *entries, size_t count, size_t *indices, size_t capacity) {
    size_t found = 0;
    for (size_t i = 0; i < count; ++i) {
        const IzLibraryEntry *entry = &entries[i];
        if (!(entry->nup || entry->archive || entry->switch1) ||
            iz_archive_inventory_root(entry->name) < 0) continue;
        if (found < capacity) indices[found] = i;
        ++found;
    }
    return found;
}

size_t iz_archive_inventory_excluded(const IzLibraryEntry *scanned, size_t scanned_count,
                                     const IzLibraryEntry *visible, size_t visible_count,
                                     IzArchiveExcluded *out, size_t capacity) {
    size_t found = 0;
    for (size_t i = 0; i < scanned_count; ++i) {
        const IzLibraryEntry *entry = &scanned[i];
        if (!(entry->nup || entry->archive || entry->switch1) || iz_archive_inventory_root(entry->name) < 0)
            continue;
        bool shown = false;
        for (size_t j = 0; j < visible_count; ++j)
            if (!strcmp(entry->name, visible[j].name)) { shown = true; break; }
        if (shown) continue;
        if (found < capacity) out[found] = (IzArchiveExcluded){
            .entry = *entry,
            .reason = iz_library_update_file(entry->name) ? IZ_ARCHIVE_EXCLUDED_UPDATE :
                      iz_library_addon_file(entry->name) ? IZ_ARCHIVE_EXCLUDED_DLC : IZ_ARCHIVE_EXCLUDED_DUPLICATE
        };
        ++found;
    }
    return found;
}

int iz_archive_inventory_root(const char *relative_path) {
    if (!iz_library_game_path(relative_path)) return -1;
    int root = -1;
    size_t longest = 0;
    for (int i = 0; iz_library_roots[i]; ++i) {
        const size_t n = strlen(iz_library_roots[i]);
        if (n > longest && !strncasecmp(relative_path, iz_library_roots[i], n) &&
            (relative_path[n] == '/' || !relative_path[n])) {
            root = i;
            longest = n;
        }
    }
    return root;
}

const char *iz_archive_inventory_format(const IzLibraryEntry *entry) {
    if (entry->nup) return "NUP";
    switch (iz_archive_kind(entry->name, NULL)) {
        case IZ_ARCHIVE_NSP: return "NSP";
        case IZ_ARCHIVE_NSZ: return "NSZ";
        case IZ_ARCHIVE_XCI: return "XCI";
        default: return "Archive";
    }
}

IzArchiveState iz_archive_inventory_state(const IzLibraryEntry *entry) {
    if (entry->incomplete) return IZ_ARCHIVE_INCOMPLETE;
    if (entry->layered_prepared) return IZ_ARCHIVE_PREPARED;
    if (entry->needs_exefs || entry->archive || entry->switch1) return IZ_ARCHIVE_NEEDS_IMPORT;
    return IZ_ARCHIVE_READY;
}

size_t iz_archive_inventory_move(size_t selected, size_t count, int delta) {
    if (!count) return 0;
    if (selected >= count) selected = count - 1;
    if (delta < 0) {
        const size_t back = (size_t)-(long long)delta;
        return back > selected ? 0 : selected - back;
    }
    const size_t forward = (size_t)delta;
    return forward >= count - selected ? count - 1 : selected + forward;
}

size_t iz_archive_inventory_find(const IzLibraryEntry *visible, size_t visible_count,
                                 const IzArchiveExcluded *excluded, size_t excluded_count,
                                 const size_t *indices, size_t count, const char *path, size_t fallback) {
    if (path && *path) for (size_t i = 0; i < count; ++i) {
        const size_t index = indices[i];
        const IzLibraryEntry *entry = index < visible_count ? &visible[index] :
            index - visible_count < excluded_count ? &excluded[index - visible_count].entry : NULL;
        if (entry && !strcmp(entry->name, path)) return i;
    }
    return count ? (fallback < count ? fallback : count - 1) : 0;
}
