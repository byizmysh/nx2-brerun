// SPDX-License-Identifier: GPL-2.0-only
#ifdef IZ_DIRECT_ENGINE
#include "direct_engine.h"
#include "direct_romfs.h"
#include "direct_profile.h"
#include "direct_external.h"
#include "../usb_source.h"
#include "../external_pc.h"
static void external_stop_watch(ExternalLibrary *ext);
static bool stop_image_work(void *context);
#include "direct_engine_digest.h"
extern const unsigned char iz_engine_start[], iz_engine_end[];

// Dialogs do not paint the library notice area. Always surface a failed
// Direct request in its own page, then return to the exact previous screen.
static void direct_note(Browser *b,const char *message) {
    snprintf(b->direct_note,sizeof b->direct_note,"%s",message);
    b->host_dialog_return=b->dialog;
    b->dialog=DIALOG_DIRECT_NOTE;
}

static bool br_direct_blocked(void) {
    return lfs_in_place() || lfs_language_pending() || iz_return_pending();
}

static void start_direct1(Browser *b, const char *self) {
    const Entry *game = &b->options_game;
    if (!envHasNextLoad()) {
        direct_note(b, "Direct needs a homebrew session with application handoff.");
        return;
    }
    LayeredWork *work = &b->layered_work;
    if (work->active || !join_path(work->path, view_path(b), game->name)) {
        direct_note(b, "Cannot open the selected game path.");
        return;
    }
    memset(&work->nsp,0,sizeof work->nsp);
    work->engine_pc[0] = 0;
    work->direct_import_requested = false;
    work->entry = *game;
    b->layered_parent = b->dialog;
    start_layered_work(b, self, LAYERED_DIRECT_INSPECT);
}

static void br_external_direct(Browser *b, const char *self, const char *folder,
                               const char *name, uint64_t size, uint64_t title) {
    ExternalLibrary *ext = &b->external;
    LayeredWork *work = &b->layered_work;
    if (ext->job || work->active) return;
    if (!envHasNextLoad()) {
        direct_note(b, "Direct needs a homebrew session with application handoff.");
        return;
    }
    const bool pc = ext->kind == IZ_EXTERNAL_PC;
    memset(&work->nsp,0,sizeof work->nsp);
    work->engine_pc[0] = 0;
    work->direct_import_requested = false;
    if (pc && iz_pc_endpoint(ext->resolved,work->engine_pc)) {
        direct_note(b, "Refresh the PC game list first.");
        return;
    }
    const int n = snprintf(work->path,sizeof work->path,"%s:%s%s%s",pc ? "net" : "usb",
        folder, name && strcmp(folder,"/") ? "/" : "", name ? name : "");
    if (folder[0] != '/' || n < 0 || (size_t)n >= sizeof work->path ||
        !br_argument_ok(work->path) || strchr(work->path, '#')) {
        direct_note(b,"Unsupported external title path. Copy to microSD instead.");
        return;
    }
    external_stop_watch(ext);
    work->entry = (Entry){.bytes=size,.title_id=title,.loose=!name,.switch1=true};
    snprintf(work->entry.name,sizeof work->entry.name,"%s", name ? name : "Switch 1");
    b->layered_parent = b->dialog;
    start_layered_work(b, self, LAYERED_DIRECT_INSPECT);
}

static const char *br_external_inspect(Browser *b) {
    LayeredWork *work = &b->layered_work;
    IzLayeredSession *l = &b->layered;
    const bool pc = !!work->engine_pc[0];
    IzExternalSource src = {0};
    char endpoint[IZ_PC_HOST_CAP];
    int rc = pc ? iz_pc_source_open(&src, work->engine_pc, stop_image_work, work, endpoint) :
                  iz_usb_source_open_cancellable(&src, stop_image_work, work);
    if (rc) return pc ? "PC Link unavailable." : "USB drive unavailable.";
    const char *path = work->path + 4;
    if (work->entry.loose) {
        IzExternalGame current;
        rc = iz_external_game_at(&src,path,&current);
        if (!rc && (current.title != work->entry.title_id || current.image_bytes != work->entry.bytes))
            rc = ESTALE;
    } else {
        BrImage image = {&src, path, work->entry.bytes, stop_image_work, work, false};
        IzSwitchArchive stream;
        if (!br_image_stream(&stream, &image)) rc = EINVAL;
        else {
            l->archive_count = iz_layered_stream_games(path, b->switch_keys, l->choices, IZ_LAYERED_ARCHIVE_TITLES,
                l->message,sizeof l->message,&stream);
            if (image.failed) rc = EIO;
        }
    }
    if (pc) iz_pc_source_close(&src);
    else if (iz_usb_source_close(&src)) return "USB did not close cleanly. Reopen BreRun.";
    if (rc) return "Cannot read this game. Check the source and refresh its game list.";
    return NULL;
}

// Only reuse a completed import for this exact base and active update.
// The import already contains the patch. Never apply it a second time.
static const char *br_direct_prepared(LayeredWork *work) {
    uint64_t id = 0, bytes = 0, probed = 0;
    unsigned char flags = 0;
    const char *bad = "Check ExeFS and RomFS on microSD. Parts may be missing, unreadable or mixed with another copy.";
    if (!iz_switch1_import_member(work->path, work->entry.collection ? work->entry.title_id : 0, work->direct_folder, &id, &flags)) {
        // The cache probe also returns a proposed directory on a miss.
        // Do not hand that directory to Direct when reusing an existing NSP.
        work->direct_folder[0]=0;
        if (work->direct_import_requested)
            return "The new copy does not match the game and selected update. Refresh the library and try again.";
        work->direct_import_requested = true;
        return NULL;
    }
    work->direct_import_requested = false;
    if ((id >> 56) != 1 || (id & 0xfff) ||
        (work->entry.title_id && work->entry.title_id != id))
        return "The prepared copy belongs to a different game. Refresh the library and try again.";
    if (!(flags & 1)) {
        work->entry.arm32 = true;
        return "This 32-bit game requires LayeredFS.";
    }
    char image[544];
    bool directory;
    uint64_t expected;
    if (!br_direct_romfs(work->direct_folder,image,sizeof image,&expected,&directory)) return bad;
    if (directory) {
        if (!iz_layered_split_image(image,&bytes) || bytes!=expected || iz_probe_exefs_title(work->direct_folder)!=id) return bad;
    } else if (!iz_probe_loose(work->direct_folder,&bytes,&probed) ||
               probed!=id || bytes!=expected) return bad;
    if (bytes < 0x50) return bad;
    work->entry.title_id = id;
    work->entry.loose = true;
    work->use_update = false;
    work->selected_update[0] = 0;
    return NULL;
}

static bool br_nsp_progress(void *context,const char *stage,uint64_t pos,uint64_t total) {
    LayeredWork *w=context;
    if (stop_image_work(w)) return false;
    BrNspSample rate;
    const BrNspPlan *p=&w->nsp;
    const bool both=p->game.target[0] && !p->game.existing && p->update.target[0] && !p->update.existing;
    const uint64_t now=armTicksToNs(armGetSystemTick()-w->started);
    if (!br_nsp_sample(&w->nsp_clock,&rate,p->required,both,stage,pos,total,now)) return true;
    char done[40], size[40];
    bytes_label(done,sizeof done,pos);
    bytes_label(size,sizeof size,total);
    mutexLock(&w->progress_lock);
    w->operations=rate.percent;
    w->nsp_rate=rate;
    snprintf(w->last_line,sizeof w->last_line,"Step %u/%u   ·   %s   ·   %s of %s",
             rate.step,rate.steps,stage,done,size);
    w->progress_changed=true;
    mutexUnlock(&w->progress_lock);
    return true;
}

// Keep card I/O and extraction of the embedded component off the UI thread.
static const char *br_direct_inspect(Browser *b) {
    LayeredWork *work = &b->layered_work;
    IzLayeredSession *l = &b->layered;
    if (br_direct_blocked()) return "Finish donor recovery in BreRun before starting Direct.";
    if (work->previous==DIALOG_ARCHIVES) {
        BrNspPlan *p=&work->nsp;
        char selected[sizeof work->selected_update]={0};
        if (iz_archive_kind(work->path,NULL)!=IZ_ARCHIVE_NSZ ||
            iz_archive_resolve_for(work->path,0,selected,false,NULL)<0)
            return "Check the NSZ and selected update before conversion.";
        if (!p->writing) {
            strcpy(work->selected_update,selected);
            if (!br_nsp_plan(p,work->path,selected,work->entry.title_id,b->switch_keys)) return p->error;
            p->manage=true;
            if (!p->required) return "The game and selected update already have NSP copies.";
        } else {
            if (!p->manage || strcmp(selected,work->selected_update)) return "The selected update changed. Review it again.";
            if (!br_nsp_write(p,b->switch_keys,br_nsp_progress,work)) return p->error;
        }
        work->direct_import_requested=true;
        return NULL;
    }
    l->archive_count = 0;
    l->message[0] = 0;
    work->direct_folder[0] = 0;
    work->direct_own_user = false;
    work->use_update = true;
    if (!work->direct_import_requested) work->selected_update[0] = 0;
    const bool external = work->previous == DIALOG_EXTERNAL_GAMES;
    if (external) {
        const char *error = br_external_inspect(b);
        if (error) return error;
    } else if (!work->entry.loose) {
        char selected[sizeof work->selected_update];
        const uint64_t member = work->entry.collection ? work->entry.title_id : 0;
        const int chosen=iz_archive_resolve_for(work->path,member,selected,false,&work->use_update);
        if (chosen<0)
            return "Check the selected update and its numbered parts in Updates & DLC.";
        if (work->direct_import_requested && strcmp(selected,work->selected_update))
            return "The selected update changed during preparation. Choose Direct again.";
        strcpy(work->selected_update,selected);
        if (iz_archive_kind(work->path,NULL)==IZ_ARCHIVE_NSZ ||
            (chosen && iz_archive_kind(work->selected_update,NULL)==IZ_ARCHIVE_NSZ)) {
            const char *error = work->nsp.writing ? NULL : br_direct_prepared(work);
            if (error) return error;
            if (work->direct_import_requested) {
                BrNspPlan *p=&work->nsp;
                if (!p->writing) {
                    if (!br_nsp_plan(p,work->path,selected,work->entry.title_id,b->switch_keys)) return p->error;
                    p->member=member;
                    if (p->required) return NULL;
                }
                if (!br_nsp_write(p,b->switch_keys,br_nsp_progress,work)) return p->error;
                strcpy(work->path,p->game.first);
                strcpy(work->selected_update,p->update.first);
                if (p->game.package.title) work->entry.title_id=p->game.package.title;
                work->direct_import_requested=br_nsp_original(&p->game) || br_nsp_original(&p->update);
                char active[512]={0};
                if (iz_archive_resolve_for(work->path,member,active,false,NULL)<0 || strcmp(active,work->selected_update))
                    return "NSP ready. Check the selected version in Updates & DLC. The original was kept.";
            }
        }
        if (!work->entry.loose && work->selected_update[0]) {
            size_t base=0;
            if (iz_archive_kind(work->selected_update,&base)!=IZ_ARCHIVE_NSP ||
                (work->selected_update[base] && strcmp(work->selected_update+base,".001")))
                return "This update requires LayeredFS. Choose an NSP or turn it off in Updates & DLC for Direct.";
        }
        if (!work->entry.loose)
            l->archive_count = iz_layered_archive_games(work->path, b->switch_keys, l->choices,
                IZ_LAYERED_ARCHIVE_TITLES, l->message, sizeof l->message);
    }
    if (!work->entry.loose) {
        if (l->archive_count < 1) return l->message[0] ? l->message : "No base game in the selected archive.";
        if (work->entry.collection) {
            int index=0;
            while (index<l->archive_count && l->choices[index].title!=work->entry.title_id) ++index;
            if (index==l->archive_count || l->archive_count<2)
                return "This XCI collection changed. Refresh the library before launching.";
            l->choices[0]=l->choices[index];
            l->archive_count=1;
            // Do not let the engine select a different patch by the shared file name.
            if (!work->selected_update[0]) work->use_update=false;
        } else if (l->archive_count>1 && !external && iz_archive_kind(work->path,NULL)==IZ_ARCHIVE_XCI) {
            return "This XCI contains multiple games. Refresh the library and choose its game card.";
        }
        if (l->archive_count == 1) {
            uint64_t id = l->choices[0].title;
            if (work->entry.title_id && id != work->entry.title_id)
                return "This image changed. Refresh the library before launching.";
            work->entry.title_id = id;
            if (!external && l->choices[0].arm32) work->entry.arm32 = true;
        }
    }
    if (work->entry.loose && !external)
        work->direct_own_user = iz_probe_startup_account(work->direct_folder[0] ? work->direct_folder : work->path)==0;
    if (l->archive_count <= 1) {
        uint64_t id = work->entry.title_id, prepared = 0;
        char folder[512];
        unsigned char flags;
        if ((id >> 56) != 1 || (id & 0xfff)) return "Select a Switch 1 base game.";
        if (!external && !work->entry.loose && iz_switch1_import_member(work->path, work->entry.collection ? id : 0, folder, &prepared, &flags) && prepared == id)
            work->entry.arm32 = !(flags & 1);
        if (work->entry.arm32) return "This 32-bit game requires LayeredFS.";
        if (!iz_game_direct_slot(work->self, id)) return "No available Direct slot. Check Saved data and your microSD card.";
    }
    if (stop_image_work(work)) return "Direct was cancelled.";
    if (!br_engine_prepare(work->self, iz_engine_start, (uintptr_t)iz_engine_end - (uintptr_t)iz_engine_start,
                           BR_ENGINE_SHA, work->engine_path, sizeof work->engine_path))
        return "Cannot verify the Direct loader on microSD. Check free space and the .runtime folder.";
    if (stop_image_work(work)) return "Direct was cancelled.";
    return br_modules_prepare(&work->module_set);
}

// This must run on the menu thread, after file checks and multi-game
// selection, before either the next NRO or its save slot is opened.
static bool br_pick_profile(Browser *b, uint64_t title, char *args, size_t room) {
    const IzLayeredSession *l = &b->layered;
    bool own = b->layered_work.direct_own_user;
    for (int i=0; i<l->archive_count && i<IZ_LAYERED_ARCHIVE_TITLES; ++i)
        if (l->choices[i].title==title) own = l->choices[i].selects_user;
    AccountUid user = {0};
    if (!own) {
        PselUiSettings picker;
        Result rc = pselUiCreate(&picker, PselUiMode_UserSelector);
        if (R_SUCCEEDED(rc)) {
            picker.settings.is_skip_enabled = false;
            pselUiSetSkipButtonEnabled(&picker,false);
            rc = pselUiShow(&picker,&user);
            b->profile_picker_returned = true;
        }
        if (R_FAILED(rc)) {
            direct_note(b,"User selection was cancelled or unavailable. Choose Direct to try again.");
            return false;
        }
        if (!accountUidIsValid(&user)) return false;
    }
    if (!br_append_profile(args,room,own ? NULL : user.uid)) {
        direct_note(b,"The launch request is too long. Shorten the file or folder name.");
        return false;
    }
    return true;
}

static void br_launch_engine(Browser *b, uint64_t title) {
    LayeredWork *work = &b->layered_work;
    char args[1792];
    b->dialog = work->previous;
    if (br_direct_blocked()) {
        direct_note(b, "Finish donor recovery before starting Direct.");
        return;
    }
    const char *target = work->entry.loose && work->direct_folder[0] ? work->direct_folder : work->path;
    if (!br_direct_args(args, sizeof args, work->engine_path, work->self, target, title,
                        !work->entry.loose, work->use_update, work->engine_pc) ||
        !br_direct_patch(args,sizeof args,work->selected_update) ||
        !br_safe_arg(args,sizeof args,b->safe_once_title,title) ||
        !br_direct_modules(args,sizeof args,work->module_set)) {
        direct_note(b, "Direct requires a Switch 1 game and a supported file name.");
        return;
    }
    if (!br_pick_profile(b,title,args,sizeof args)) return;
    if (br_direct_blocked()) {
        direct_note(b,"Finish donor recovery before starting Direct.");
        return;
    }
    if (!envHasNextLoad() || R_FAILED(envSetNextLoad(work->engine_path, args))) {
        direct_note(b, "Could not start Direct. Reopen BreRun and try again.");
        return;
    }
    // Mark the resolved slot only after a successful handoff request. The
    // separate game engine never links the browser's network or ZIP code.
#ifdef BR_DAV_UI
    br_dav_mark_direct(work->self,title,0);
#endif
    if (work->previous != DIALOG_EXTERNAL_GAMES) remember_launch_focus(b, work->path);
    b->exit_requested = true;
}

static void br_direct_begin_import(Browser *b) {
    b->dialog=DIALOG_NSP;
}

static bool br_nsp_input(Browser *b,const char *self,u64 keys) {
    LayeredWork *work=&b->layered_work;
    BrNspPlan *p=&work->nsp;
    if (keys & HidNpadButton_B) {
        b->dialog=p->finished && !p->manage ? DIALOG_NONE : work->previous;
        return true;
    }
    if (!p->finished) {
        if (!(keys & HidNpadButton_A) || !p->space_known || p->required>p->available) return false;
        b->dialog=work->previous;
        p->writing=true;
        start_layered_work(b,self,LAYERED_DIRECT_INSPECT);
        return true;
    }
    if (!(keys & (HidNpadButton_A|HidNpadButton_X))) return false;
    b->dialog=work->previous=p->manage ? DIALOG_ARCHIVES : DIALOG_NONE;
    work->direct_import_requested=false;
    if ((keys & HidNpadButton_X) && !(keys & HidNpadButton_A) &&
        (br_direct_blocked() || !br_nsp_remove_source(p))) {
        direct_note(b,"NSZ cleanup stopped. Check the remaining files on microSD before playing.");
        return true;
    }
    if (!p->manage) br_launch_engine(b,work->entry.title_id);
    return true;
}

// This picker belongs to a single Direct request. Never dispatch from the
// last worker action, which can outlive a cancellation or a failed scan.
static bool br_direct_choice(Browser *b, u64 keys) {
    IzLayeredSession *l = &b->layered;
    if (l->screen != IZ_LFS_CHOOSE_DIRECT) return false;
    if ((keys & HidNpadButton_B) || l->archive_count < 1 || l->archive_count > IZ_LAYERED_ARCHIVE_TITLES ||
        l->cursor < 0 || l->cursor >= l->archive_count) {
        b->dialog = b->layered_work.previous;
    } else if (keys & grid_up) {
        if (l->cursor > 0) --l->cursor;
        return true;
    } else if (keys & grid_down) {
        if (l->cursor + 1 < l->archive_count) ++l->cursor;
        return true;
    } else if (keys & HidNpadButton_A) {
        br_launch_engine(b, l->choices[l->cursor].title);
    } else return false;
    l->screen = IZ_LFS_SETTINGS;
    l->cursor = l->archive_count = 0;
    return true;
}

static void br_direct_finish(Browser *b) {
    LayeredWork *work = &b->layered_work;
    IzLayeredSession *l = &b->layered;
    if (work->engine_error) {
        b->dialog = work->previous;
        direct_note(b, work->engine_error);
    } else if (work->direct_import_requested) {
        br_direct_begin_import(b);
    } else if (l->archive_count > 1) {
        l->history_count = l->cursor = 0;
        l->screen = IZ_LFS_CHOOSE_DIRECT;
        snprintf(l->name, sizeof l->name, "%.127s", display_name(&work->entry));
        b->dialog = DIALOG_LAYERED;
    } else br_launch_engine(b, work->entry.title_id);
}
#endif
