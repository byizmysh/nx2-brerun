// SPDX-License-Identifier: GPL-2.0-or-later
#include "game_card.h"
#include "layered/save_slot.h"
#include "layered/session.h"
#include "settings.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

// Missing settings follow the launcher's defaults. An inaccessible or malformed
// file is different: the card cannot reliably identify the requested route.
static bool card_config(const char *dir, IzLayeredSettings *cfg, bool *saved) {
    if ((*saved = iz_layered_settings_read(dir, cfg))) return true;
    const char *files[] = {"layered.cfg", "layered.cfg.previous"};
    for (unsigned i = 0; i < 2; ++i) {
        char path[704]; struct stat st;
        int n = snprintf(path, sizeof path, "%s/%s", dir, files[i]);
        if (n < 0 || (size_t)n >= sizeof path || !lstat(path, &st) || errno != ENOENT) return false;
    }
    return true;
}

static void card_accounts(const char *path, unsigned slot, void (*names)(IzSaveProfiles *), char out[128]) {
    strcpy(out, "Saved profiles unavailable");
    char child[768];
    struct stat st;
    if (lstat(path, &st)) {
        if (errno == ENOENT) strcpy(out, "No SD profiles in this slot");
        return;
    }
    if (!S_ISDIR(st.st_mode)) return;
    DIR *d = opendir(path);
    if (!d) return;
    unsigned count = 0;
    IzSaveProfile sample[2] = {0};
    bool ok = true;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(d);
        if (!entry) { ok = errno == 0; break; }
        const char *id = entry->d_name;
        if (strlen(id) != 32 || strspn(id, "0123456789abcdefABCDEF") != 32) continue;
        const int n = snprintf(child, sizeof child, "%s/%s", path, id);
        if (n < 0 || (size_t)n >= sizeof child || lstat(child, &st) || !S_ISDIR(st.st_mode)) { ok = false; break; }
        if (count < 2) memcpy(sample[count].uid, id, 33);
        ++count;
    }
    if (closedir(d) || !ok) return;
    if (!count) { strcpy(out, "No SD profiles in this slot"); return; }
    if (count > 2) { snprintf(out, 128, "SD profiles in slot %u: %u", slot, count); return; }
    IzSaveProfiles profiles = {.items = sample, .count = count};
    if (names) names(&profiles);
    char labels[2][48];
    for (unsigned i = 0; i < count; ++i) {
        if (*sample[i].nickname) snprintf(labels[i], sizeof labels[i], "%s", sample[i].nickname);
        else snprintf(labels[i], sizeof labels[i], "UID ...%.8s", sample[i].uid + 24);
    }
    snprintf(out, 128, "Slot %u profiles: %s%s%s", slot, labels[0], count == 2 ? ", " : "", count == 2 ? labels[1] : "");
}

// Keep the card scan shallow and bounded. Empty profile folders are made
// by some games even if the player never writes a save. The import worker
// checks the complete tree before it can copy anything.
static bool profile_has_data(const char *profile, bool *found) {
    DIR *d=opendir(profile);
    if (!d) return false;
    bool valid=false;
    for (unsigned n=0;n<3;n++) {
        errno=0;
        const struct dirent *e=readdir(d);
        if (!e) { valid=!errno; break; }
        if (!strcmp(e->d_name,".") || !strcmp(e->d_name,"..")) continue;
        char path[IZ_HISTORY_PATH];
        int length=snprintf(path,sizeof path,"%s/%s",profile,e->d_name);
        struct stat st;
        valid=length>0 && length<(int)sizeof path && !lstat(path,&st) &&
              (S_ISDIR(st.st_mode) || S_ISREG(st.st_mode));
        if (valid) *found=true;
        break;
    }
    return !closedir(d) && valid;
}

static bool slot_has_profile(const char *slot) {
    DIR *d=opendir(slot);
    if (!d) return false;
    bool complete=false,found=false;
    char uids[8][33];
    unsigned count=0;
    // At most eight profiles, device, dot, dot-dot and the end marker.
    for (unsigned n=0;n<12;n++) {
        errno=0;
        const struct dirent *e=readdir(d);
        if (!e) { complete=!errno; break; }
        const char *name=e->d_name;
        if (!strcmp(name,".") || !strcmp(name,"..")) continue;
        if (strlen(name)==32 && strspn(name,"0123456789abcdefABCDEF")==32) {
            if (count>=8) break;
            bool duplicate=false;
            for (unsigned k=0;k<count;k++) if (!strcasecmp(uids[k],name)) duplicate=true;
            if (duplicate) break;
            memcpy(uids[count++],name,33);
        } else if (strcmp(name,"device") || !iz_device_save_tree(slot)) break;
        // An unrecognized root entry, including a pending snapshot marker,
        // disqualifies this slot even if an earlier profile contained data.
        char path[IZ_HISTORY_PATH];
        int length=snprintf(path,sizeof path,"%s/%s",slot,name);
        struct stat st;
        if (length<1 || length>=(int)sizeof path || lstat(path,&st) || !S_ISDIR(st.st_mode) ||
            (!found && !profile_has_data(path,&found))) break;
    }
    return !closedir(d) && complete && found;
}

// Card worker only. A hint never authorizes a copy. The save worker will
// re-open the title, enumerate profiles and re-check the empty destination.
static bool direct_first_play(const char *data) {
    char path[IZ_HISTORY_PATH];
    struct stat st;
    if (snprintf(path,sizeof path,"%s/saves/direct",data)>=(int)sizeof path) return false;
    if (!lstat(path,&st)) {
        if (!S_ISDIR(st.st_mode)) return false;
        DIR *direct=opendir(path);
        if (!direct) return false;
        bool empty=true;
        errno=0;
        struct dirent *entry;
        while ((entry=readdir(direct))) {
            if (strcmp(entry->d_name,".") && strcmp(entry->d_name,"..")) { empty=false; break; }
        }
        int error=errno;
        if (closedir(direct) || error || !empty) return false;
    } else if (errno!=ENOENT) return false;
    for (unsigned i=1;i<=9;i++) {
        if (!iz_game_slot_path(data,i,path,sizeof path) || lstat(path,&st) || !S_ISDIR(st.st_mode)) continue;
        if (slot_has_profile(path)) return true;
    }
    return false;
}

// Describe the requested roots, never claim they loaded successfully.
// A profile's save binding only applies to LayeredFS.
static void card_mod_labels(IzGameCardDetails *out, const IzModSummary *mods) {
    out->mod_warning = mods->missing;
    if (!mods->count) {
        strcpy(out->mods, mods->fallback ? "Mods: mods/ folder" : "Mods: none selected");
    } else {
        char names[154];
        br_display_copy(names, sizeof names, mods->names);
        if (mods->missing) snprintf(out->mods, sizeof out->mods, "Missing mod folder  /  %s", names);
        else if (mods->count > 2) snprintf(out->mods, sizeof out->mods, "Mods (%u): %s  +%u",
                                        mods->count, names, mods->count - 2);
        else snprintf(out->mods, sizeof out->mods, "Mods: %s", names);
    }
    if (*mods->profile) snprintf(out->profile, sizeof out->profile, "Matches profile: %s", mods->profile);
}

void iz_game_card_direct(const char *self, uint64_t title, IzGameCardDetails *out) {
    *out = (IzGameCardDetails){.direct=true,.route_known=true};
    // Resolve once. Slot discovery may check both installations on SD.
    // Always use the same path for the label, import hint and timestamps.
    char data[IZ_HISTORY_PATH]={0};
    if (iz_game_save_path(self,title,out->slot_path,sizeof out->slot_path)) {
        const char *leaf=strrchr(out->slot_path,'/');
        const size_t suffix=sizeof "/saves/direct"-1;
        if (leaf && (size_t)(leaf-out->slot_path)>suffix && !memcmp(leaf-suffix,"/saves/direct",suffix)) {
            out->slot=iz_game_slot_number(leaf+1);
            memcpy(data,out->slot_path,(size_t)(leaf-out->slot_path)-suffix);
        }
    }
    if (!out->slot) {
        out->slot_path[0]=0;
        strcpy(out->route, "Direct save slot unavailable");
        return;
    }
    snprintf(out->route, sizeof out->route, "Direct loader  /  Slot %u", out->slot);
    out->offer_import=direct_first_play(data);
    strcpy(out->accounts, out->offer_import ? "Copy a LayeredFS save on first play" : "Choose a slot in Saved data");
    IzModSummary mods;
    if (iz_modsets_summary(data, &mods)) card_mod_labels(out, &mods);
    else {
        out->mod_warning=true;
        strcpy(out->mods, "Mod settings unavailable");
    }
}

void iz_game_card_read(const char *self, const IzLibraryEntry *game, bool host_usable,
                       uint64_t host_title, void (*names)(IzSaveProfiles *), IzGameCardDetails *out) {
    *out = (IzGameCardDetails){0};
    if (!game->title_id) { strcpy(out->route, "Save details need a game ID"); return; }
    if (game->nup && ((game->title_id >> 56) != 1 || game->switch2_edition)) {
        bool layered;
        if (!iz_read_game_layered_launch(self, game->title_id, &layered)) {
            strcpy(out->route, "Launch method unavailable");
            return;
        }
        if (!layered) { iz_game_card_direct(self, game->title_id, out); return; }
    }
    char data[IZ_HISTORY_PATH], defaults_dir[IZ_HISTORY_PATH];
    IzLayeredSettings cfg;
    bool saved;
    if (!iz_layered_game_data(self, game->title_id, game->switch1, data, sizeof data) ||
        !card_config(data, &cfg, &saved)) { strcpy(out->route, "Save settings unavailable"); return; }
    if (!saved) {
        if (!iz_app_data_path(self, ".launch", defaults_dir, sizeof defaults_dir) ||
            !card_config(defaults_dir, &cfg, &saved)) { strcpy(out->route, "Default save settings unavailable"); return; }
        const IzLibrarySettings library=iz_load_library_settings();
        cfg.slot=library.save_slot;
        if (game->loose && !game->layered_only && (game->title_id>>56)==4 && cfg.method==IZ_LAYERED_AUTO) {
            if (library.route_error) { strcpy(out->route,"Launch method unavailable"); return; }
            if (library.layered2) cfg.method=IZ_LAYERED_ENABLED;
        }
        if (game->switch1) { cfg.mode = IZ_DONOR_AUTO; cfg.donor = 0; cfg.self = false; }
    }
    const bool direct_possible = !game->nup && !game->switch1 && !game->layered_only && !game->needs_exefs;
    if (direct_possible && (cfg.method == IZ_LAYERED_DIRECT || (cfg.method == IZ_LAYERED_AUTO &&
        (!host_usable || (game->loose && (game->title_id >> 56) == 4))))) {
        iz_game_card_direct(self, game->title_id, out); return;
    }
    out->route_known = true;
    IzModSummary mods;
    if (!iz_modsets_summary(data, &mods)) { strcpy(out->route, "LayeredFS save and mod settings unavailable"); return; }
    card_mod_labels(out, &mods);
    unsigned slot = mods.slot > 0 ? (unsigned)mods.slot : cfg.slot;
    if (!game->switch1 && !game->archive && !mods.slot && !cfg.slot_selected)
        slot = iz_layered_initial_slot(self, game->title_id, data, slot, cfg.self_slot);
    uint64_t donor = iz_layered_configured_donor(&cfg, game->switch1, host_title);
    bool own = iz_layered_donor_is_self(donor, game->title_id);
    const bool may_run_direct = direct_possible && cfg.method == IZ_LAYERED_AUTO && !game->layered_prepared;
    char direct[40] = "Direct slot unavailable";
    if (may_run_direct) {
        const unsigned direct_slot = iz_game_direct_slot(self, game->title_id);
        if (direct_slot) snprintf(direct, sizeof direct, "Direct slot %u", direct_slot);
    }
    if (own) {
        slot = cfg.self_slot;
        if (slot) snprintf(out->route, sizeof out->route, may_run_direct ?
            "Auto  /  self slot %u or %s" : "Own installed game  /  self slot %u", slot, direct);
        else {
            if (may_run_direct) snprintf(out->route, sizeof out->route, "Auto  /  system save or %s", direct);
            else strcpy(out->route, "Own installed game  /  system save");
            return;
        }
    } else if (may_run_direct) {
        snprintf(out->route, sizeof out->route, "Auto  /  LayeredFS slot %u or %s", slot, direct);
    } else if (!donor && cfg.self) {
        if (cfg.self_slot) snprintf(out->route, sizeof out->route, "Donor slot %u  /  own game: slot %u", slot, cfg.self_slot);
        else snprintf(out->route, sizeof out->route, "Donor slot %u  /  own game: system save", slot);
    } else snprintf(out->route, sizeof out->route, "LayeredFS  /  slot %u%s", slot, mods.slot ? " (mod profile binding)" : "");
    if (!game->switch1 && !game->nup && !direct_possible && cfg.method == IZ_LAYERED_DIRECT)
        snprintf(out->route, sizeof out->route, "LayeredFS required  /  check launch method");
    if (slot) {
        out->slot = slot;
        if (iz_layered_slot_path(data, slot, out->slot_path, sizeof out->slot_path)) {
            card_accounts(out->slot_path, slot, names, out->accounts);
        } else {
            out->slot_path[0] = 0;
            strcpy(out->accounts, "Saved profiles unavailable");
        }
        out->times.modified.state = out->times.snapshot.state = IZ_CARD_TIME_READING;
    }
}

void iz_game_card_times(const char *self, const IzLibraryEntry *game, const IzGameCardDetails *details,
                        IzSaveContinue run, void *context, IzCardTimes *times) {
    *times = (IzCardTimes){0};
    if (!details->slot || details->direct) return;
    time_t modified = 0, snapshot = 0;
    bool unconfirmed = false;
    char roots[IZ_HISTORY_ROOTS][IZ_HISTORY_PATH];
    size_t count = 0;
    if (run && !run(context)) return;
    bool ok = details->slot_path[0] && iz_save_slot_modified(details->slot_path, &modified, run, context);
    times->modified = (IzCardTime){!ok ? IZ_CARD_TIME_UNKNOWN : modified ? IZ_CARD_TIME_FOUND : IZ_CARD_TIME_EMPTY, modified};
    if (run && !run(context)) return;
    ok = iz_save_history_roots(self, game->title_id, game->switch1, roots, &count) &&
         iz_save_latest_snapshot(roots, count, details->slot, &snapshot, &unconfirmed, run, context);
    times->snapshot = (IzCardTime){!ok ? IZ_CARD_TIME_UNKNOWN : snapshot ? IZ_CARD_TIME_FOUND :
        unconfirmed ? IZ_CARD_TIME_UNCONFIRMED : IZ_CARD_TIME_EMPTY, snapshot};
}
