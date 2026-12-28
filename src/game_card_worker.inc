#include <limits.h>

static bool card_key_equal(const Entry *a, const Entry *b) {
    return a->title_id == b->title_id && a->bytes == b->bytes && a->parts == b->parts &&
        a->package_version == b->package_version && a->collection == b->collection &&
        a->directory == b->directory && a->incomplete == b->incomplete && a->loose == b->loose &&
        !strcmp(a->nup_index,b->nup_index) && !strcmp(a->display_version, b->display_version) && a->source_key == b->source_key && a->switch1 == b->switch1 &&
        a->switch2_edition == b->switch2_edition && a->nup == b->nup && a->archive == b->archive && a->needs_exefs == b->needs_exefs &&
        a->arm32 == b->arm32 && a->layered_only == b->layered_only && a->layered_prepared == b->layered_prepared && !strcmp(a->name, b->name);
}

static bool card_still_wanted(void *context) {
    CardWorker *work = context;
    return !atomic_load_explicit(&work->stop, memory_order_relaxed);
}

static void write_card_export(CardWorker *work);
static void finish_card_export(Browser *b);
static void queue_selected_detail(Browser *b, const Entry *game);

#ifdef IZ_HAS_SWITCH1
#include "switch1/card_content.h"
// Read a summary once for visible cards and exported shortcuts.
// Never enumerate all available patches or read full game payloads for a card.
static void card_content(CardWorker *work) {
    const Entry *game = &work->request;
    char path[512], data[704];
    if (!game->switch1 || game->directory || game->loose || game->incomplete ||
        !work->archive_reader[0] || !card_still_wanted(work) || !join_path(path, sd_root, game->name)) return;
    IzSwitchArchivePreview meta;
    if (!iz_switch1_member_preview(path, work->archive_reader, game->collection ? game->title_id : 0, false, false, NULL, &meta) ||
        (game->title_id && meta.title != game->title_id) || !card_still_wanted(work)) return;
    IzDlcList *list = calloc(1, sizeof *list);
    if (list) list->game = meta.title;
    bool scanned = list && iz_game_data_path(work->self, meta.title, data, sizeof data) &&
                   iz_dlc_card_scan(list,path,data,&work->dlc_index);
    br_card_content(&work->result, &meta, scanned ? list : NULL);
    free(list);
}
#endif

static void card_launch_details(CardWorker *work) {
#ifdef IZ_DIRECT_ENGINE
    if (!work->layered1 && work->request.title_id && (work->request.switch1 || work->request.loose) &&
        switch1_can_direct(&work->request)) {
        iz_game_card_direct(work->self,work->request.title_id,&work->result);
        return;
    }
#endif
    iz_game_card_read(work->self,&work->request,work->host_usable,work->host_id,history_profile_names,&work->result);
}

// Publish a coherent copy before a potentially recursive slot walk. The UI
// never reads result until done, and never writes either copy while active.
static void card_snapshot(CardWorker *work) {
    card_launch_details(work);
#ifdef IZ_HAS_SWITCH1
    card_content(work);
    char data[704];
    if (work->request.title_id && card_still_wanted(work) &&
        iz_game_data_path(work->self,work->request.title_id,data,sizeof data))
        work->result.graphics=switch1_can_direct(&work->request) ?
            br_direct_graphics_history(data,work->request.title_id) : br_graphics_history(data);
#endif
    if (work->result.times.modified.state == IZ_CARD_TIME_READING && card_still_wanted(work)) {
        if (!work->exporting) {
            work->summary=work->result;
            atomic_store_explicit(&work->summary_ready,true,memory_order_release);
        }
        iz_game_card_times(work->self, &work->request, &work->result, card_still_wanted, work, &work->result.times);
    }
}

static void card_worker_read(void *context) {
    CardWorker *work = context;
    for (;;) {
        waitSingle(waiterForUEvent(&work->wake), UINT64_MAX);
        if (atomic_load_explicit(&work->stopping, memory_order_acquire)) return;
#ifdef IZ_HAS_SWITCH1
        if (work->reset_dlc) iz_dlc_index_drop(&work->dlc_index);
#endif
        if (work->exporting) write_card_export(work);
        else card_snapshot(work);
        atomic_store_explicit(&work->done, true, memory_order_release);
    }
}

static bool start_card_reader(CardWorker *work) {
    if (work->started || work->unavailable) return work->started;
    ueventCreate(&work->wake, true);
    atomic_init(&work->summary_ready,false);
    atomic_init(&work->done, false);
    atomic_init(&work->stopping, false);
    atomic_init(&work->stop, false);
    Result rc = threadCreate(&work->thread, card_worker_read, work, NULL, 0x80000, 0x32, -2);
    if (R_SUCCEEDED(rc)) {
        rc = threadStart(&work->thread);
        if (R_FAILED(rc)) threadClose(&work->thread);
    }
    work->started = R_SUCCEEDED(rc);
    work->unavailable = !work->started;
    if (work->started) work->recent = calloc(IZ_CARD_RECENT_COUNT, sizeof *work->recent);
    return work->started;
}

static void card_worker_join(CardWorker *work) {
    if (!work->started) return;
    atomic_store_explicit(&work->stop, true, memory_order_release);
    atomic_store_explicit(&work->stopping, true, memory_order_release);
    ueventSignal(&work->wake);
    threadWaitForExit(&work->thread);
    threadClose(&work->thread);
#ifdef IZ_HAS_SWITCH1
    iz_dlc_index_drop(&work->dlc_index);
#endif
    free(work->recent);
    work->recent = NULL;
    work->recent_count = 0;
    work->started = work->active = false;
}

static IzRecentCard *recent_card(CardWorker *work, const Entry *entry) {
    for (unsigned i = 0; i < work->recent_count; ++i)
        if (card_key_equal(entry, &work->recent[i].game)) return &work->recent[i];
    return NULL;
}

static void remember_card(CardWorker *w, uint64_t now) {
    if (!w->recent) return;
    IzRecentCard *slot=recent_card(w,&w->request);
    if (!slot && w->recent_count<IZ_CARD_RECENT_COUNT) slot=&w->recent[w->recent_count++];
    if (!slot) {
        slot=w->recent;
        for (unsigned i=1;i<w->recent_count;i++)
            if (w->recent[i].last_use<slot->last_use) slot=&w->recent[i];
    }
    *slot=(IzRecentCard){.game=w->request,.details=w->result,.last_use=now};
}

static void forget_card(CardWorker *w, const Entry *game) {
#ifdef IZ_HAS_SWITCH1
    if (game->switch1) w->dlc_dirty=true;
#endif
    for (unsigned i=0;i<w->recent_count;) {
        const Entry *e=&w->recent[i].game;
        if ((game->title_id && e->title_id==game->title_id) || !strcmp(game->name,e->name))
            w->recent[i]=w->recent[--w->recent_count];
        else ++i;
    }
}

static void request_card(Browser *b,const char *self,const Entry *entry) {
    CardWorker *work=&b->card;
    work->self = self;
#ifdef IZ_HAS_SWITCH1
    work->reset_dlc=work->dlc_dirty || !work->recent_count;
    work->dlc_dirty=false;
    strcpy(work->archive_reader, b->switch_keys);
#endif
    work->request = *entry;
    work->request_generation = work->generation;
    work->host_usable = b->layered.support.usable;
    work->host_id = b->host_program_id;
    work->layered1 = b->original_global_settings.layered1;
    atomic_store_explicit(&work->summary_ready,false,memory_order_relaxed);
    atomic_store_explicit(&work->done, false, memory_order_relaxed);
    atomic_store_explicit(&work->stop, false, memory_order_relaxed);
    work->active = true;
    ueventSignal(&work->wake);
}

// One bounded pass per selection, nearest neighbours first. No polling once
// complete, no reads beyond the visible shelf, no redraw for a neighbour.
static void warm_game_card(Browser *b,const char *self,size_t first,size_t page) {
    CardWorker *w=&b->card;
    if (!w->recent || !w->wanted || w->active || !b->card_ready) return;
    while (w->warm_cursor<2*page) {
        unsigned pos=w->warm_cursor++, delta=1+pos/2;
        if ((pos&1) && delta>b->selected) continue;
        size_t i=(pos&1) ? b->selected-delta : b->selected+delta;
        if (i<first || i-first>=page || i>=b->count || b->items[i].hidden ||
            recent_card(w,&b->items[i])) continue;
        request_card(b,self,&b->items[i]);
        return;
    }
    w->warm_cursor=UINT_MAX;
}

// Only the UI thread owns the cache. A completed neighbour can become the
// selection while in flight, but a rescan or edit always cancels that work.
static bool update_game_card(Browser *b, const char *self, uint64_t now, bool idle) {
    CardWorker *work = &b->card;
    const Entry *entry = library_game(b) && b->dialog == DIALOG_NONE && b->selected < b->count &&
        !b->items[b->selected].hidden ?
        &b->items[b->selected] : NULL;
    bool changed=false;
    if (entry && (!work->wanted || !card_key_equal(entry,&work->key))) {
        IzRecentCard *cached=recent_card(work,entry);
        bool same_job=work->active && work->wanted && work->request_generation==work->generation &&
            (cached || (!work->exporting && card_key_equal(entry,&work->request)));
        work->key=*entry;
        work->wanted=true;
        if (!same_job) ++work->generation;
        work->warm_cursor=0;
        work->selected_at=now;
        b->card_ready=cached!=NULL;
        if (cached) cached->last_use=now;
        b->card_details=cached ? cached->details : (IzGameCardDetails){0};
        changed=true;
    } else if (!entry) {
        if (work->wanted) {
            work->wanted=false;
            ++work->generation;
            b->card_ready=false;
        }
        // Merely opening a browser or the transport chooser does not change
        // a game. A completed import rescans, and global defaults invalidate
        // snapshots only when their new values have actually been saved.
        if (!library_game(b)) work->recent_count=0;
        else if (b->dialog!=DIALOG_NONE && b->dialog!=DIALOG_OPTIONS && b->dialog!=DIALOG_CARDS &&
                 b->dialog!=DIALOG_GLOBAL_SETTINGS && b->dialog!=DIALOG_TRANSFER &&
                 b->dialog!=DIALOG_USB_TRANSFER && b->dialog!=DIALOG_EXTERNAL_SOURCES &&
                 b->dialog!=DIALOG_GLOBAL_LANGUAGE && b->dialog!=DIALOG_CONFIRM_GLOBAL &&
                 b->dialog!=DIALOG_SETTINGS && b->dialog!=DIALOG_PERFORMANCE &&
                 b->dialog!=DIALOG_ROOM && b->dialog!=DIALOG_EXEFS &&
                 b->dialog!=DIALOG_REPORTED_MEMORY && b->dialog!=DIALOG_CONFIRM_SETTINGS &&
                 b->dialog!=DIALOG_LANGUAGE && b->dialog!=DIALOG_GAME_FOLDER &&
                 b->dialog!=DIALOG_TRANSPORT && b->dialog!=DIALOG_TRANSFER_STOP)
            forget_card(work,&work->key);
    }
    if (work->active && work->request_generation!=work->generation)
        atomic_store_explicit(&work->stop,true,memory_order_relaxed);
    if (work->active && atomic_load_explicit(&work->done,memory_order_acquire)) {
        work->active=false;
        bool current=work->request_generation==work->generation && card_still_wanted(work);
        if (work->exporting) {
            if (current && !work->reuse_details && work->wanted) remember_card(work,now);
            finish_card_export(b);
            work->exporting=false;
        } else if (current && work->wanted) {
            remember_card(work,now);
            if ((!b->card_ready || b->card_details.times.modified.state==IZ_CARD_TIME_READING) &&
                card_key_equal(&work->request,&work->key)) {
                b->card_details=work->result;
                b->card_ready=true;
                queue_selected_detail(b,&work->request);
                changed=true;
            }
        }
    }
    if (work->active && !work->exporting && work->wanted && !b->card_ready &&
        work->request_generation==work->generation && card_key_equal(&work->request,&work->key) &&
        atomic_load_explicit(&work->summary_ready,memory_order_acquire)) {
        b->card_details=work->summary;
        b->card_ready=true;
        changed=true;
    }
    if (work->active || !work->wanted || b->card_ready ||
        (!idle && now-work->selected_at<IZ_CARD_BASICS_NS)) return changed;
    if (!start_card_reader(work)) {
        strcpy(b->card_details.route,"Could not read game details");
        b->card_ready=true;
        return true;
    }
    request_card(b,self,&work->key);
    return changed;
}
