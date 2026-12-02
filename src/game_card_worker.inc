static bool card_key_equal(const Entry *a, const Entry *b) {
    return a->title_id == b->title_id && a->source_key == b->source_key && a->switch1 == b->switch1 &&
        a->nup == b->nup && a->archive == b->archive && a->needs_exefs == b->needs_exefs &&
        a->layered_only == b->layered_only && a->layered_prepared == b->layered_prepared && !strcmp(a->name, b->name);
}

static bool card_still_wanted(void *context) {
    CardWorker *work = context;
    return !atomic_load_explicit(&work->stop, memory_order_relaxed);
}

static void card_worker_read(void *context) {
    CardWorker *work = context;
    iz_game_card_read(work->self, &work->request, work->host_usable, work->host_id, history_profile_names, &work->result);
    atomic_store_explicit(&work->basics_ready, true, memory_order_release);
    iz_game_card_times(work->self, &work->request, &work->result, card_still_wanted, work, &work->times);
    atomic_store_explicit(&work->done, true, memory_order_release);
}

static void card_worker_join(CardWorker *work) {
    if (!work->active) return;
    atomic_store_explicit(&work->stop, true, memory_order_relaxed);
    threadWaitForExit(&work->thread);
    threadClose(&work->thread);
    work->active = false;
}

// Only the menu thread changes wanted, key or generation. A worker owns the
// request and result until joined. Moving away and back invalidates both jobs.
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
        for (unsigned i = 0; i < work->recent_count; ++i) {
            const IzRecentCard *cached = &work->recent[i];
            if (now - cached->read_at < IZ_CARD_REUSE_NS && card_key_equal(entry, &cached->game)) {
                b->card_details = cached->details;
                b->card_ready = true;
                break;
            }
        }
        if (entry->nup) {
            b->card_details = iz_direct_card();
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
    if (work->active && work->wanted && !b->card_ready && work->request_generation == work->generation &&
        atomic_load_explicit(&work->basics_ready, memory_order_acquire)) {
        b->card_details = work->result;
        b->card_ready = true;
        changed = true;
    }
    if (idle && work->active && atomic_load_explicit(&work->done, memory_order_acquire)) {
        card_worker_join(work);
        if (work->wanted && work->request_generation == work->generation) {
            b->card_details = work->result;
            b->card_details.times = work->times;
            IzRecentCard *cached = &work->recent[work->next_recent];
            *cached = (IzRecentCard){.game=work->request, .details=b->card_details, .read_at=now};
            const unsigned capacity = sizeof work->recent / sizeof work->recent[0];
            work->next_recent = (work->next_recent + 1) % capacity;
            if (work->recent_count < capacity) ++work->recent_count;
            b->card_ready = true;
            changed = true;
        }
    }
    if (work->active || !work->wanted || b->card_ready || !idle || now - work->selected_at < IZ_CARD_SETTLE_NS)
        return changed;
    work->self = self;
    work->request = work->key;
    work->request_generation = work->generation;
    work->host_usable = b->layered.support.usable;
    work->host_id = b->host_program_id;
    atomic_init(&work->done, false);
    atomic_init(&work->basics_ready, false);
    atomic_init(&work->stop, false);
    Result rc = threadCreate(&work->thread, card_worker_read, work, NULL, 0x18000, 0x31, -2);
    if (R_SUCCEEDED(rc)) {
        rc = threadStart(&work->thread);
        if (R_FAILED(rc)) threadClose(&work->thread);
    }
    if (R_SUCCEEDED(rc)) work->active = true;
    else {
        b->card_details = (IzGameCardDetails){0};
        strcpy(b->card_details.route, "Could not read game details");
        b->card_ready = true;
    }
    return b->card_ready || changed;
}
