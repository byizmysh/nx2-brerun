// SPDX-License-Identifier: GPL-2.0-only
// Dated backups contain the entire Direct tree (including non-account files).
// Never treat them as LayeredFS snapshots or stage inside saves/direct.
static bool direct_stamp(const char *s) {
    if (strnlen(s, 20) != 19) return false;
    for (unsigned i = 0; i < 19; i++)
        if ((i == 8 || i == 15) ? s[i] != '-' : (s[i] < '0' || s[i] > '9')) return false;
    return true;
}

static int direct_newest(const void *a, const void *b) {
    const IzDirectBackup *x = a, *y = b;
    int order = strcmp(y->stamp, x->stamp);
    if (order) return order;
    if (x->slot!=y->slot) return (int)x->slot-(int)y->slot;
    return strcmp(x->profile,y->profile);
}

static bool direct_directory(const char *path, bool *missing) {
    struct stat st;
    *missing = false;
    if (!lstat(path, &st)) return S_ISDIR(st.st_mode);
    *missing = errno == ENOENT;
    return *missing;
}

static bool direct_root(const char *data, char *root, bool *missing) {
    char folder[PATH_SIZE];
    if (!return_directory(data) || !iz_game_layout_ready(data) || !iz_direct_slots_ready(data) ||
        !join(folder, data, "backups") || !direct_directory(folder, missing)) return false;
    return *missing || (join(root, folder, "direct") && direct_directory(root, missing));
}

#include "direct_import.inc"

IzSaveBackupResult iz_direct_list(const char *self, uint64_t title, IzDirectBackups *list) {
    free(list->items);
    *list = (IzDirectBackups){.mode = IZ_DIRECT_LIST,.include_layered=list->include_layered,.offer=list->offer};
    char data[PATH_SIZE], root[PATH_SIZE], folder[PATH_SIZE], path[PATH_SIZE];
    bool missing;
    if (!iz_game_data_path(self, title, data, sizeof data) ||
        !direct_root(data, root, &missing)) return IZ_SAVE_BACKUP_ERROR;
    const bool no_backups=missing;
    if (missing && !list->include_layered) return IZ_SAVE_BACKUP_EMPTY;
    unsigned active = iz_game_direct_slot(self, title);
    unsigned reserved = 0;
    if (!active || ((title >> 56) == 1 && !iz_switch1_reserved_slots(self, title, &reserved)))
        return IZ_SAVE_BACKUP_ERROR;
    for (unsigned slot = 1; slot <= 9; slot++) {
        char leaf[12];
        snprintf(leaf, sizeof leaf, "slot-%u", slot);
        if (!iz_direct_slot_path(data, slot, path, sizeof path) || !direct_directory(path, &missing))
            return IZ_SAVE_BACKUP_ERROR;
        if (list->offer) {
            if (!missing) return IZ_SAVE_BACKUP_INVALID_SNAPSHOT;
            if (slot==active && !(reserved & (1u<<slot))) list->target=slot;
        } else if (missing && !list->target && slot != active && !(reserved & (1u << slot))) list->target = slot;
        if (list->include_layered) {
            IzDirectBackup profiles[8];
            unsigned count;
            if (!direct_profiles(data,slot,profiles,&count)) return IZ_SAVE_BACKUP_ERROR;
            for (unsigned i=0;i<count;i++) {
                if (list->count%32==0) {
                    if (list->count>=16384) return IZ_SAVE_BACKUP_ERROR;
                    void *p=realloc(list->items,(list->count+32)*sizeof *list->items);
                    if (!p) return IZ_SAVE_BACKUP_ERROR;
                    list->items=p;
                }
                profiles[i].fresh=list->offer;
                list->items[list->count++]=profiles[i];
            }
        }
        if (no_backups || list->offer) continue;
        if (!join(folder, root, leaf) || !direct_directory(folder, &missing)) return IZ_SAVE_BACKUP_ERROR;
        if (missing) continue;
        uint64_t remaining;
        DIR *dir = iz_open_save_directory(folder, &remaining);
        if (!dir) return IZ_SAVE_BACKUP_ERROR;
        bool ok = true;
        while (ok) {
            const struct dirent *entry = iz_next_save_entry(dir, &remaining, &ok);
            if (!entry) break;
            if (!direct_stamp(entry->d_name)) continue;
            if (!join(path, folder, entry->d_name) || !return_directory(path)) { ok = false; break; }
            if (list->count % 32 == 0) {
                if (list->count >= 16384) { ok = false; break; }
                void *p = realloc(list->items, (list->count + 32) * sizeof *list->items);
                if (!p) { ok = false; break; }
                list->items = p;
            }
            IzDirectBackup *item = &list->items[list->count++];
            *item = (IzDirectBackup){.slot=slot};
            memcpy(item->stamp, entry->d_name, sizeof item->stamp);
        }
        if (closedir(dir) || !ok) return IZ_SAVE_BACKUP_ERROR;
    }
    if (!list->count) return IZ_SAVE_BACKUP_EMPTY;
    qsort(list->items, list->count, sizeof *list->items, direct_newest);
    return IZ_SAVE_BACKUP_DONE;
}

IzSaveBackupResult iz_direct_restore(const char *self, uint64_t title, const IzDirectBackup *item, unsigned slot) {
    char data[PATH_SIZE], root[PATH_SIZE], folder[PATH_SIZE], source[PATH_SIZE], stage[PATH_SIZE];
    char target[PATH_SIZE], saves[PATH_SIZE], leaf[16];
    bool missing;
    unsigned active = iz_game_direct_slot(self, title);
    if (!item || !direct_stamp(item->stamp) || item->slot < 1 || item->slot > 9 ||
        !active || ((slot==active)!=(item->fresh && item->profile[0])) || slot < 1 || slot > 9) return IZ_SAVE_BACKUP_INVALID_SNAPSHOT;
    unsigned reserved;
    if ((title >> 56) == 1 && (!iz_switch1_reserved_slots(self, title, &reserved) ||
        (reserved & (1u << slot)))) return IZ_SAVE_BACKUP_INVALID_SNAPSHOT;
    snprintf(leaf, sizeof leaf, "slot-%u", item->slot);
    char device[PATH_SIZE]={0};
    if (!iz_game_data_path(self,title,data,sizeof data) || !direct_root(data,root,&missing))
        return IZ_SAVE_BACKUP_INVALID_SNAPSHOT;
    if (item->profile[0]) {
        if (!direct_import_source(data,item,source,device) || !join(root,data,"backups"))
            return IZ_SAVE_BACKUP_INVALID_SNAPSHOT;
    } else if (missing || !join(folder,root,leaf) || !return_directory(folder) ||
               !join(source,folder,item->stamp) || !return_directory(source)) return IZ_SAVE_BACKUP_INVALID_SNAPSHOT;
    if (!iz_game_layout_prepare(data) || !iz_direct_slot_path(data, slot, target, sizeof target) ||
        !save_parent_directory(target, saves) || !direct_directory(target, &missing) || !missing ||
        !create_staging_directory(stage, root, ".restore-")) return IZ_SAVE_BACKUP_ERROR;
    unsigned char *buf = malloc(2 * BUFFER_SIZE);
    bool ok = direct_copy_verified(source,device,stage,buf);
    free(buf);
    if (!ok || !sync_prepared_save(stage, root) || active != iz_game_direct_slot(self, title) ||
        (item->profile[0] && !direct_import_source(data,item,source,device)) ||
        ((title >> 56) == 1 && (!iz_switch1_reserved_slots(self, title, &reserved) || (reserved & (1u << slot)))) ||
        !publish_new_directory(stage, target)) {
        clear_save_stage(stage);
        return IZ_SAVE_BACKUP_ERROR;
    }
    return sync_save_directory(saves) && sync_save_directory(root) ? IZ_SAVE_BACKUP_DONE :
           IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED;
}

// A working save can be duplicated without manufacturing a backup first.
// Use a private staging tree and publish exclusively into a vacant slot.
// The reservation check covers Direct, LayeredFS and both sets of backups.
IzSaveBackupResult iz_direct_duplicate(const char *self, uint64_t title, unsigned from, unsigned *to) {
    if (!to) return IZ_SAVE_BACKUP_ERROR;
    *to = 0;
    char data[PATH_SIZE], source[PATH_SIZE], stage[PATH_SIZE], root[PATH_SIZE], target[PATH_SIZE];
    const unsigned active = iz_game_direct_slot(self, title);
    unsigned reserved;
    if (!title || !active || from < 1 || from > 9 || !iz_game_data_path(self,title,data,sizeof data) ||
        !return_directory(data) || !iz_game_layout_ready(data) || !iz_direct_slots_ready(data) ||
        !iz_direct_slot_path(data,from,source,sizeof source) || !return_directory(source) ||
        !save_parent_directory(source,root) || !return_directory(root) ||
        !iz_switch1_reserved_slots(self,title,&reserved)) return IZ_SAVE_BACKUP_ERROR;
    reserved |= (1u << from) | (1u << active);
    unsigned slot = 1;
    while (slot <= 9 && (reserved & (1u << slot))) ++slot;
    if (slot > 9) return IZ_SAVE_BACKUP_NO_SLOT;
    if (!iz_direct_slot_path(data,slot,target,sizeof target) ||
        !create_staging_directory(stage,data,".duplicate-")) return IZ_SAVE_BACKUP_ERROR;
    unsigned char *buf = malloc(2 * BUFFER_SIZE);
    bool ok = direct_copy_verified(source,"",stage,buf);
    free(buf);
    char current[PATH_SIZE];
    if (!ok || !sync_prepared_save(stage,data) ||
        active != iz_game_direct_slot(self,title) || !iz_game_data_path(self,title,current,sizeof current) ||
        strcmp(current,data) || !iz_switch1_reserved_slots(self,title,&reserved) ||
        (reserved & (1u << slot)) || !publish_new_directory(stage,target)) {
        clear_save_stage(stage);
        return IZ_SAVE_BACKUP_ERROR;
    }
    *to = slot;
    return sync_save_directory(root) && sync_save_directory(data) ? IZ_SAVE_BACKUP_DONE : IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED;
}
