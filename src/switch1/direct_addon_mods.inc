// SPDX-License-Identifier: GPL-2.0-only
#include "addon_names.h"
#include "addon_report.h"
#include <errno.h>
#include <dirent.h>
#include <sys/stat.h>

// Index each enabled pack once. The same path offset in two images must
// never refer to the same open file. Each image owns its own loose paths.
typedef struct BrAddonRoot {
    struct BrAddonRoot *next;
    unsigned index;
    char path[];
} BrAddonRoot;

typedef struct {
    BrAddonRoot *head, *tail;
    unsigned count;
} BrAddonSources;

static void br_drop_addons(BrAddonSources *list) {
    while (list->head) {
        BrAddonRoot *next = list->head->next;
        free(list->head);
        list->head = next;
    }
    *list = (BrAddonSources){0};
}

static bool br_index_addons(BrAddonSources *list, const char *path, bool flat) {
    if (!list) return true;
    const char *pack = strstr(path, "/mods/");
    if (!pack) return true;
    const char *sub = strchr(pack + 6, '/');
    if (flat ? sub != NULL : (!sub || strcmp(sub, "/romfs"))) return true;
    size_t n = flat ? strlen(path) : (size_t)(sub - path);
    char folder[FS_MAX_PATH + 5];
    if (n + sizeof "/aoc/0000" > sizeof folder) return false;
    memcpy(folder, path, n);
    memcpy(folder + n, "/aoc", 5);
    struct stat st;
    if (lstat(folder, &st)) return errno == ENOENT;
    if (!S_ISDIR(st.st_mode)) return false;
    DIR *dir = opendir(folder);
    if (!dir) return false;
    bool ok = true;
    for (;;) {
        errno = 0;
        const struct dirent *entry = readdir(dir);
        if (!entry) { ok = !errno; break; }
        unsigned index = br_addon_number(entry->d_name, "");
        if (!index) continue;
        folder[n + 4] = '/';
        memcpy(folder + n + 5, entry->d_name, 5);
        if (lstat(folder, &st) || !S_ISDIR(st.st_mode) || list->count >= 4096) { ok = false; break; }
        BrAddonRoot *root = malloc(sizeof *root + n + 10);
        if (!root) { ok = false; break; }
        root->index = index;
        root->next = NULL;
        strcpy(root->path, folder);
        if (list->tail) list->tail->next = root;
        else list->head = root;
        list->tail = root;
        ++list->count;
    }
    return !closedir(dir) && ok;
}
