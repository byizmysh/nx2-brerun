static bool card_key_equal(const Entry *a, const Entry *b) {
    return a->title_id == b->title_id && a->source_key == b->source_key && a->switch1 == b->switch1 &&
        a->nup == b->nup && a->archive == b->archive && a->needs_exefs == b->needs_exefs &&
        a->layered_only == b->layered_only && a->layered_prepared == b->layered_prepared && !strcmp(a->name, b->name);
}

static bool card_still_wanted(void *context) {
    CardWorker *work = context;
    return !atomic_load_explicit(&work->stop, memory_order_relaxed);
}

static void write_card_export(CardWorker *work);
static void finish_card_export(Browser *b);
static void queue_selected_detail(Browser *b, const Entry *game);

static void card_worker_read(void *context) {
    CardWorker *work = context;
    for (;;) {
        waitSingle(waiterForUEvent(&work->wake), UINT64_MAX);
        if (atomic_load_explicit(&work->stopping, memory_order_acquire)) return;
        if (work->exporting)
            write_card_export(work);
        else if (work->reading_dates)
            iz_game_card_times(work->self, &work->request, &work->result, card_still_wanted, work, &work->times);
        else
            iz_game_card_read(work->self, &work->request, work->host_usable, work->host_id, history_profile_names, &work->result);
        atomic_store_explicit(&work->done, true, memory_order_release);
    }
}

static bool start_card_reader(CardWorker *work) {
    if (work->started || work->unavailable) return work->started;
    ueventCreate(&work->wake, true);
    atomic_init(&work->done, false);
    atomic_init(&work->stopping, false);
    atomic_init(&work->stop, false);
    Result rc = threadCreate(&work->thread, card_worker_read, work, NULL, 0x18000, 0x32, -2);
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
    free(work->recent);
    work->recent = NULL;
    work->recent_count = work->next_recent = 0;
    work->started = work->active = false;
}

static IzRecentCard *recent_card(CardWorker *work, const Entry *entry) {
    for (unsigned i = 0; i < work->recent_count; ++i)
        if (card_key_equal(entry, &work->recent[i].game)) return &work->recent[i];
    return NULL;
}

// The reader owns a single copied request until done. Only the UI owns the
// selection. A superseded or invalidated result cannot replace the active card.
static bool update_game_card(Browser *b, const char *self, uint64_t now, bool idle) {
    CardWorker *work = &b->card;
    const Entry *entry = library_game(b) && b->dialog == DIALOG_NONE && b->selected < b->count ?
        &b->items[b->selected] : NULL;
    bool changed = false;
    if (entry && (!work->wanted || !card_key_equal(entry, &work->key))) {
        work->key = *entry;
        work->wanted = true;
        ++work->generation;
        work->selected_at = now;
        b->card_ready = false;
        const IzRecentCard *cached = recent_card(work, entry);
        if (cached && now - cached->read_at < IZ_CARD_REUSE_NS) {
            b->card_details = cached->details;
            b->card_ready = true;
        }
        changed = true;
    } else if (!entry && work->wanted) {
        work->wanted = false;
        work->recent_count = work->next_recent = 0;
        ++work->generation;
        b->card_ready = false;
    }
    if (work->active && work->request_generation != work->generation)
        atomic_store_explicit(&work->stop, true, memory_order_relaxed);
    if (work->active && atomic_load_explicit(&work->done, memory_order_acquire)) {
        work->active = false;
        if (work->exporting) {
            finish_card_export(b);
            work->exporting = false;
        } else if (work->wanted && work->request_generation == work->generation) {
            b->card_details = work->result;
            if (work->reading_dates) b->card_details.times = work->times;
            b->card_ready = true;
            IzRecentCard *cached = recent_card(work, &work->request);
            if (!cached && work->recent) {
                cached = &work->recent[work->next_recent];
                work->next_recent = (work->next_recent + 1) % IZ_CARD_RECENT_COUNT;
                if (work->recent_count < IZ_CARD_RECENT_COUNT) ++work->recent_count;
            }
            if (cached) *cached = (IzRecentCard){.game=work->request, .details=b->card_details, .read_at=now};
            if (b->card_details.times.modified.state != IZ_CARD_TIME_READING)
                queue_selected_detail(b, &work->request);
            changed = true;
        }
    }
    if (work->active || !work->wanted) return changed;
    if (b->card_ready) {
        // Recursive timestamp reads may wait for quiet without holding back the route and profile.
        if (!idle || b->card_details.times.modified.state != IZ_CARD_TIME_READING ||
            now - work->selected_at < IZ_CARD_SETTLE_NS) return changed;
    } else if (now - work->selected_at < IZ_CARD_BASICS_NS) return changed;
    if (!start_card_reader(work)) {
        b->card_details = (IzGameCardDetails){0};
        strcpy(b->card_details.route, "Could not read game details");
        b->card_ready = true;
        return true;
    }
    work->reading_dates = b->card_ready;
    if (work->reading_dates) work->result = b->card_details;
    work->self = self;
    work->request = work->key;
    work->request_generation = work->generation;
    work->host_usable = b->layered.support.usable;
    work->host_id = b->host_program_id;
    atomic_store_explicit(&work->done, false, memory_order_relaxed);
    atomic_store_explicit(&work->stop, false, memory_order_relaxed);
    work->active = true;
    ueventSignal(&work->wake);
    return changed;
}
