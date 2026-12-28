// SPDX-License-Identifier: GPL-2.0-only
// Adapter for the Switch 1 Direct RomFS index. Use the same game data path,
// source order, flag and pack selection as the library and LayeredFS.
#include "../layered/modsets.h"
extern int br_mods(IzVisitModDir visit, void *ctx, char *error, size_t room);

#include "direct_addon_mods.inc"

typedef struct {
    BrAddonSources *addons;
    Rom *rom;
    FsFileSystem *sd;
    char path[FS_MAX_PATH];
    size_t root;
    unsigned nodes;
} BrModTree;

static bool br_scan_mods(BrModTree *tree, u32 parent, size_t used, unsigned depth, bool flat) {
    if (depth > 16) return false;
    FsDir dir;
    if (fsFsOpenDirectory(tree->sd, tree->path, FsDirOpenMode_ReadDirs | FsDirOpenMode_ReadFiles, &dir)) return false;
    // Keep batches off the stack. A failed read must never publish half a pack.
    enum { batch = 8 };
    FsDirectoryEntry *entries = malloc(batch * sizeof *entries);
    bool ok = entries != NULL;
    Rom *r = tree->rom;
    while (ok) {
        s64 got = 0;
        if (fsDirRead(&dir, &got, batch, entries) || got < 0 || got > batch) { ok = false; break; }
        if (!got) break;
        for (s64 e = 0; ok && e < got; ++e) {
            const char *leaf = entries[e].name;
            const size_t len = strnlen(leaf, sizeof entries[e].name);
            if (!len || len == sizeof entries[e].name || used + 1 + len >= sizeof tree->path ||
                ++tree->nodes > 150000 || strchr(leaf, '/')) { ok = false; break; }
            if (flat && iz_modset_flat_metadata(leaf)) continue;
            tree->path[used] = '/';
            memcpy(tree->path + used + 1, leaf, len + 1);
            const bool folder = entries[e].type == FsDirEntryType_Dir;
            if (!iz_mod_resource_path(tree->path + tree->root + 1) ||
                (!folder && (entries[e].type != FsDirEntryType_File || entries[e].file_size < 0))) {
                ok = false;
                break;
            }
            u32 slot;
            if (child_find(r, parent, (const u8 *)leaf, (u32)len, !folder, &slot) != NONE) { ok = false; break; }
            char *kept = loose_add(r, tree->path, used + len + 1);
            if (!kept) { ok = false; break; }
            const u8 *name = (const u8 *)(kept + used + 1);
            if (folder) {
                u32 child = dir_under(r, parent, name, (u32)len);
                ok = child != NONE && br_scan_mods(tree, child, used + len + 1, depth + 1, false);
            } else {
                ok = !file_put(r, parent, name, (u32)len, 2, (u64)entries[e].file_size, (u64)(kept - r->loose), 0);
            }
            tree->path[used] = 0;
        }
    }
    free(entries);
    fsDirClose(&dir);
    return ok;
}

static bool br_lay_mod(void *ctx, const char *path, bool flat) {
    BrModTree *tree = ctx;
    if (!tree->sd || strncmp(path, "sdmc:/", 6) || strlen(path + 5) >= sizeof tree->path) return false;
    if (!br_index_addons(tree->addons, path, flat)) return false;
    strcpy(tree->path, path + 5);
    tree->root = strlen(tree->path);
    const u32 before = tree->rom->replaced, extra = tree->rom->added;
    if (!br_scan_mods(tree, 0, tree->root, 0, flat)) return false;
    nx2_log("[mods] %s: %u replaced, %u added\n", path, (u64)(tree->rom->replaced-before), (u64)(tree->rom->added-extra));
    return true;
}

static bool br_apply_addons(const BrAddonSources *list, unsigned index, Rom *rom, FsFileSystem *sd) {
    BrModTree pack = {.rom = rom, .sd = sd};
    for (const BrAddonRoot *root = list->head; root; root = root->next) {
        if (root->index == index && !br_lay_mod(&pack, root->path, false)) return false;
    }
    return true;
}
