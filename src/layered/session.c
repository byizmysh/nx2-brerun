#include "session.h"
#include "../save_backup.h"
#include "../settings.h"
#include <switch.h>

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define GAME_ROOT "sdmc:/nx2-brerun/games"

void iz_layered_log_support(const char *app, const LfsSupport *support) {
    char path[512];
    if (!iz_sibling_path(app, IZ_LAYERED_STATUS_LOG, path, sizeof(path))) return;
    FILE *file = fopen(path, "w");
    if (!file) return;
    fprintf(file, "kaiHEN answered: %s\nProtocol: %d\nLayeredFS phase: %d\nLayeredFS usable: %s\n%s\n",
            support->answered ? "yes" : "no", support->protocol, support->phase,
            support->usable ? "yes" : "no", support->why);
    fclose(file);
}

static bool ready_folder(const char *directory) {
    struct stat status;
    return !mkdir(directory, 0777) || (errno == EEXIST && !stat(directory, &status) && S_ISDIR(status.st_mode));
}

static void data_path(IzLayeredSession *l, const char *app) {
    l->data[0] = 0;
    if (l->id && !iz_game_data_path(app, l->id, l->data, 199)) l->data[0] = 0;
}

static void read_folder(IzLayeredSession *l, const char *app, const char *path) {
    if (!iz_layered_folder(path, &l->metadata) || !l->metadata.title) return;
    const int n = snprintf(l->folder, sizeof(l->folder), "%s", path);
    if (n < 0 || n >= (int)sizeof(l->folder) || strpbrk(l->folder, "\t\r\n")) {
        l->folder[0] = 0;
        return;
    }
    l->id = l->metadata.title;
    data_path(l, app);
}

static void read_extraction(IzLayeredSession *l, const char *app) {
    if (!l->id) return;
    char target[256];
    snprintf(target, sizeof(target), GAME_ROOT "/%016llx", (unsigned long long)l->id);
    read_folder(l, app, target);
}

bool iz_layered_duplicate(uint64_t id, const char *version) {
    if (!id || !*version) return false;
    char path[256];
    snprintf(path, sizeof(path), GAME_ROOT "/%016llx", (unsigned long long)(id & ~UINT64_C(0xfff)));
    IzLayeredMetadata m;
    return iz_layered_folder(path, &m) && m.title == (id & ~UINT64_C(0xfff)) && !strcmp(m.version, version);
}

static LfsGame make_request(IzLayeredSession *l) {
    snprintf(l->slot, sizeof(l->slot), "%.*s/save-lfs-%u", 198, l->data, l->settings.slot);
    snprintf(l->self_slot, sizeof(l->self_slot), "%.*s/save-lfs-%u", 198, l->data, l->settings.self_slot);
    snprintf(l->mods, sizeof(l->mods), "%.*s/mods", 198, l->data);
    struct stat st;
    return (LfsGame){.home = l->folder, .data = l->data, .saves = l->slot,
        .mods = !stat(l->mods, &st) && S_ISDIR(st.st_mode) ? l->mods : NULL,
        .name = l->name, .title = l->id, .kind = l->metadata.kind, .aspace = l->metadata.aspace,
        .save = l->metadata.save, .journal = l->metadata.journal, .mode = (int)l->settings.mode,
        .chosen = l->settings.donor, .self = l->settings.self, .whole = l->settings.whole,
        .self_saves = l->settings.self_slot ? l->self_slot : NULL,
        .card_save = iz_layered_slot_size(l->slot), .ngc = l->settings.ngc,
        .warned = l->save_ok, .bits_ok = l->bits_ok, .svc_ok = l->services_ok};
}

void iz_layered_preview(IzLayeredSession *l) {
    memset(&l->preview, 0, sizeof(l->preview));
    if (!l->support.usable || !l->folder[0] || !l->data[0]) return;
    const LfsGame game = make_request(l);
    lfs_preview(&game, &l->preview);
}

void iz_layered_open(IzLayeredSession *l, const char *app, const char *path, const char *name,
                     uint64_t id, bool nup, bool archive, bool direct) {
    LfsSupport support = l->support;
    memset(l, 0, sizeof(*l));
    l->support = support;
    l->id = id & ~UINT64_C(0xfff);
    l->metadata.aspace = -1;
    l->nup = nup;
    l->archive = archive;
    l->direct = direct;
    l->cursor = IZ_LAYERED_ROWS - 1;
    snprintf(l->path, sizeof(l->path), "%s", path);
    snprintf(l->name, sizeof(l->name), "%s", name);
    if (archive) iz_find_import_keys(app, l->keys, sizeof(l->keys));
    data_path(l, app);
    if (!iz_sibling_path(app, ".launch", l->settings_root, sizeof(l->settings_root))) l->settings_root[0] = 0;
    iz_layered_settings_read(l->settings_root, &l->defaults);
    if (l->support.usable) {
        if (nup || archive) read_extraction(l, app);
        else read_folder(l, app, path);
    }
    if (!iz_layered_settings_read(l->data, &l->settings)) l->settings = l->defaults;
    iz_layered_preview(l);
}

void iz_layered_choose_archive(IzLayeredSession *l, const char *app) {
    l->id = l->archive_title = l->choices[l->cursor].title;
    l->unpack_bytes = l->choices[l->cursor].bytes;
    if (l->choices[l->cursor].name[0])
        snprintf(l->name, sizeof(l->name), "%s", l->choices[l->cursor].name);
    data_path(l, app);
    read_extraction(l, app);
    if (!iz_layered_settings_read(l->data, &l->settings)) l->settings = l->defaults;
    iz_layered_preview(l);
    l->screen = l->folder[0] ? IZ_LFS_SETTINGS : IZ_LFS_EXTRACT;
    l->cursor = IZ_LAYERED_ROWS - 1;
}

void iz_layered_begin_unpack(IzLayeredSession *l) {
    if (!l->id || !l->data[0] || !ready_folder("sdmc:/nx2-brerun") || !ready_folder(GAME_ROOT)) {
        snprintf(l->message, sizeof(l->message), "Could not create the extraction folder on the SD card.");
    } else {
        char destination[256];
        snprintf(destination, sizeof(destination), GAME_ROOT "/%016llx", (unsigned long long)l->id);
        if (iz_layered_unpack(l->path, destination, l->keys, l->nup, l->archive_title, l->message, sizeof(l->message))) {
            l->screen = IZ_LFS_EXTRACTING;
            return;
        }
    }
    l->screen = IZ_LFS_MESSAGE;
}

bool iz_layered_finish_unpack(IzLayeredSession *l, const char *app) {
    if (l->extraction.error[0]) {
        snprintf(l->message, sizeof(l->message), "%s", l->extraction.error);
    } else {
        read_extraction(l, app);
        if (l->folder[0]) {
            iz_layered_preview(l);
            l->screen = l->nup ? IZ_LFS_REMOVE_SOURCE : IZ_LFS_SETTINGS;
            return true;
        }
        snprintf(l->message, sizeof(l->message), "The extracted folder has no readable game metadata.");
    }
    l->screen = IZ_LFS_MESSAGE;
    return false;
}

int iz_layered_start(IzLayeredSession *l) {
    if (!l->data[0] || !l->folder[0] || !ready_folder(l->data)) {
        snprintf(l->message, sizeof(l->message), "Could not open the game's data or content folder.");
        return -1;
    }
    LfsGame game = make_request(l);
    if (l->preview.donor) {
        game.mode = IZ_DONOR_TITLE;
        game.chosen = l->preview.donor;
    }
    return lfs_launch(&game, l->message, sizeof(l->message));
}

const char *iz_layered_kind(const IzLayeredSession *l) {
    switch (l->metadata.kind) {
        case 1: return "Switch game (64-bit)";
        case 2: return "Switch 2 game";
        case 3: return "Switch 2 Edition";
        case 4: return "Switch game (32-bit)";
        default: return "Type is checked after unpacking";
    }
}

void iz_layered_import(IzLayeredSession *l, const char *app) {
    char source[512];
    if (!l->data[0] || !iz_game_save_path(app, l->id, source, sizeof(source))) {
        snprintf(l->message, sizeof(l->message), "The game must have a known title ID to copy its save.");
        return;
    }
    const unsigned slot = l->preview.self && l->settings.self_slot ? l->settings.self_slot : l->settings.slot;
    snprintf(l->slot, sizeof(l->slot), "%.*s/save-lfs-%u", 198, l->data, slot);
    struct stat st;
    if (!lstat(l->slot, &st)) {
        snprintf(l->message, sizeof(l->message), "Choose an unused slot. Slot %u already exists.", slot);
        return;
    }
    AccountUid users[8];
    s32 count = 0;
    Result rc = accountInitialize(AccountServiceType_Application);
    if (R_SUCCEEDED(rc)) {
        rc = accountListAllUsers(users, 8, &count);
        accountExit();
    }
    if (R_FAILED(rc) || count < 1 || count > 8) {
        snprintf(l->message, sizeof(l->message), "Could not read the console's users (0x%x).", rc);
        return;
    }
    char names[8][33];
    for (s32 i = 0; i < count; ++i)
        snprintf(names[i], sizeof(names[i]), "%016llx%016llx",
                 (unsigned long long)users[i].uid[1], (unsigned long long)users[i].uid[0]);
    const IzSaveBackupResult copied = iz_import_save_slot(source, l->slot, names, count);
    const char *message = copied == IZ_SAVE_BACKUP_DONE ? "Direct-loader save copied to the selected LayeredFS slot." :
        copied == IZ_SAVE_BACKUP_EMPTY ? "There is no direct-loader save to copy." :
        "The save could not be copied. Check that the card is writable and the slot is unused.";
    snprintf(l->message, sizeof(l->message), "%s", message);
    if (copied == IZ_SAVE_BACKUP_DONE) iz_layered_preview(l);
}
