/* One request at a time. The worker owns the copied request and its pixels
 * until it signals completion. Only the UI owns the displayed cover slots. */
static uint64_t cover_retry_deadline(void) {
    return armTicksToNs(armGetSystemTick()) + UINT64_C(10000000000);
}

static bool recent_cover_miss(const CoverWorker *work, uint64_t now) {
    if (!work->library || !work->entry.art_key) return false;
    for (size_t i = 0; i < sizeof work->misses / sizeof *work->misses; ++i) {
        if (work->misses[i].key == work->entry.art_key && work->misses[i].epoch == work->requested_epoch &&
            now < work->misses[i].until && (work->warm || work->misses[i].visible)) return true;
    }
    return false;
}

static void remember_cover_miss(CoverWorker *work) {
    if (!work->library || !work->entry.art_key) return;
    const size_t i = work->next_miss++ % (sizeof work->misses / sizeof *work->misses);
    work->misses[i].key = work->entry.art_key;
    work->misses[i].epoch = work->requested_epoch;
    work->misses[i].until = cover_retry_deadline();
    work->misses[i].visible = !work->warm;
}

static void read_cover_worker(void *context) {
    CoverWorker *work = context;
    for (;;) {
        waitSingle(waiterForUEvent(&work->wake), UINT64_MAX);
        if (atomic_load_explicit(&work->stopping, memory_order_acquire)) return;
        // A displayed image can be displaced during a keypress. Reclaim its
        // storage here, away from the controller and animation loop.
        cover_clear(&work->image);
        const Entry *entry = &work->entry;
        const bool cached = work->warm ? iz_library_cover_exists(work->cache, entry->art_key) :
            work->library && iz_library_cover_read(work->cache, entry->art_key, &work->image);
        work->disk_ready = !work->warm && cached;
        if (!cached && work->source[0] && (!work->library || entry->art_key || entry->title_id) &&
            !recent_cover_miss(work, armTicksToNs(armGetSystemTick()))) {
            if (read_game_cover(work->keys, entry, work->source, &work->image)) {
                if (work->library) work->disk_ready = iz_library_cover_write(work->cache, entry->art_key, &work->image);
            } else remember_cover_miss(work);
        }
        if (work->warm) cover_clear(&work->image);
        atomic_store_explicit(&work->ready, true, memory_order_release);
    }
}

static bool start_cover_worker(CoverWorker *work) {
    if (work->started || work->unavailable) return work->started;
    ueventCreate(&work->wake, true);
    atomic_init(&work->ready, false);
    atomic_init(&work->stopping, false);
    Result rc = threadCreate(&work->thread, read_cover_worker, work, NULL, 0x80000, 0x32, -2);
    if (R_SUCCEEDED(rc)) {
        rc = threadStart(&work->thread);
        if (R_FAILED(rc)) threadClose(&work->thread);
    }
    work->started = R_SUCCEEDED(rc);
    work->unavailable = !work->started;
    return work->started;
}

static void stop_cover_worker(CoverWorker *work) {
    if (!work->started) return;
    atomic_store_explicit(&work->stopping, true, memory_order_release);
    ueventSignal(&work->wake);
    threadWaitForExit(&work->thread);
    threadClose(&work->thread);
    cover_clear(&work->image);
    work->started = false;
}

// A newly published disk file can rejoin the batch reader after a previous miss.
static void forget_disk_miss(CachedCovers *cache, uint64_t key) {
    for (size_t i = 0; i < sizeof cache->missed / sizeof *cache->missed; ++i)
        if (cache->missed[i] == key) cache->missed[i] = 0;
}

// Both readers publish on the UI thread. An empty result can never replace a
// ready image. Reuse an existing empty slot, returning displaced pixels to
// the reader so reclamation stays out of the input loop.
static bool publish_cover(Browser *b, const Entry *entry, Cover *image, bool retryable) {
    CoverSlot *slot = NULL;
    for (size_t i = 0; i < sizeof b->covers / sizeof *b->covers; ++i) {
        CoverSlot *candidate = &b->covers[i];
        if (!candidate->used || candidate->key != entry->art_key || strcmp(candidate->name, entry->name)) continue;
        if (candidate->image.pixels) return false;
        slot = candidate;
    }
    if (!slot) {
        slot = &b->covers[b->next_cover++ % (sizeof b->covers / sizeof *b->covers)];
        slot->revision = b->next_cover;
    }
    const Cover displaced = slot->image;
    slot->key = entry->art_key;
    slot->used = true;
    slot->image = *image;
    slot->retry_at = !image->pixels && retryable ? cover_retry_deadline() : 0;
    strcpy(slot->name, entry->name);
    *image = displaced;
    return slot->image.pixels != NULL;
}

static bool take_cover(Browser *b) {
    CoverWorker *work = &b->cover_worker;
    if (!work->busy || !atomic_load_explicit(&work->ready, memory_order_acquire)) return false;
    bool changed = false;
    if (work->epoch == work->requested_epoch) {
        if (work->disk_ready && work->library) forget_disk_miss(&b->cached_covers, work->entry.art_key);
        if (!work->warm)
            changed = publish_cover(b, &work->entry, &work->image,
                                    !work->library || work->entry.art_key || work->entry.title_id);
    }
    work->busy = false;
    return changed;
}

static void queue_cover(Browser *b, const Entry *entry, bool warm) {
    CoverWorker *work = &b->cover_worker;
    if (!start_cover_worker(work)) return;
    work->requested_epoch = work->epoch;
    work->entry = *entry;
    work->library = b->view == VIEW_LIBRARY;
    work->warm = warm;
    strcpy(work->keys, b->switch_keys);
    strcpy(work->cache, b->cache_dir);
    work->busy = true;
    if (!join_path(work->source, view_path(b), entry->name)) work->source[0] = 0;
    atomic_store_explicit(&work->ready, false, memory_order_relaxed);
    ueventSignal(&work->wake);
}

#include "cached_covers.inc"

static bool load_next_cover(Browser *b, bool allow_warm) {
    bool changed = take_cover(b);
    size_t first = 0, end = 0;
    if (b->view == VIEW_LIBRARY && b->count) {
        const size_t pos = (size_t)(b->scroll + 0.5);
        first = pos / TILE_STRIDE * GAME_COLUMNS;
        end = ((pos + GRID_BOTTOM - GRID_Y - 1) / TILE_STRIDE + 1) * GAME_COLUMNS;
        if (end > b->count) end = b->count;
    }
    if (update_cached_covers(b, first, end)) changed = true;
    if (b->cover_worker.busy || b->cover_worker.unavailable || !b->count || b->view == VIEW_SAVES) return changed;
    const Entry *selected = &b->items[b->selected];
    if (has_cover_source(selected) && !find_cover(b, selected)) {
        if (!awaiting_cached_cover(b, selected)) queue_cover(b, selected, false);
        return changed;
    }
    if (b->view != VIEW_LIBRARY) return changed;
    for (size_t i = first; i < end; ++i) {
        const Entry *entry = &b->items[i];
        if (has_cover_source(entry) && !find_cover(b, entry)) {
            if (!awaiting_cached_cover(b, entry)) queue_cover(b, entry, false);
            return changed;
        }
    }
    if (allow_warm && *b->cache_dir && !b->scanning && b->cover_warm < b->count) {
        const Entry *entry = &b->items[b->cover_warm++];
        if (entry->art_key && !find_cover(b, entry)) queue_cover(b, entry, true);
    }
    return changed;
}
