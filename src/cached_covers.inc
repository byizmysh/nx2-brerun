/* One reader for finished .rgba files, independent of the sole archive/writer
 * thread. Release/acquire on completed transfers each result individually.
 * Once published, even its displaced pixels belong to the UI until the next
 * request. The worker never accesses a published slot again during that batch. */
static void read_cached_covers(void *context) {
    CachedCovers *cache = context;
    for (;;) {
        waitSingle(waiterForUEvent(&cache->wake), UINT64_MAX);
        if (atomic_load_explicit(&cache->stopping, memory_order_acquire)) return;
        for (unsigned i = 0; i < cache->count; ++i) {
            if (atomic_load_explicit(&cache->cancel, memory_order_acquire)) break;
            cover_clear(&cache->batch[i].image);
            iz_library_cover_read(cache->dir, cache->batch[i].key, &cache->batch[i].image);
            atomic_store_explicit(&cache->completed, i + 1, memory_order_release);
        }
        // Unused slots can still own images displaced by an earlier page.
        for (size_t i = cache->count; i < sizeof cache->batch / sizeof *cache->batch; ++i)
            cover_clear(&cache->batch[i].image);
        atomic_store_explicit(&cache->done, true, memory_order_release);
    }
}

static bool start_cached_covers(CachedCovers *cache) {
    if (cache->started || cache->unavailable) return cache->started;
    ueventCreate(&cache->wake, true);
    atomic_init(&cache->completed, 0);
    atomic_init(&cache->done, false);
    atomic_init(&cache->cancel, false);
    atomic_init(&cache->stopping, false);
    Result rc = threadCreate(&cache->thread, read_cached_covers, cache, NULL, 0x10000, 0x32, -2);
    if (R_SUCCEEDED(rc)) {
        rc = threadStart(&cache->thread);
        if (R_FAILED(rc)) threadClose(&cache->thread);
    }
    cache->started = R_SUCCEEDED(rc);
    cache->unavailable = !cache->started;
    return cache->started;
}

static void stop_cached_covers(CachedCovers *cache) {
    if (!cache->started) return;
    atomic_store_explicit(&cache->cancel, true, memory_order_release);
    atomic_store_explicit(&cache->stopping, true, memory_order_release);
    ueventSignal(&cache->wake);
    threadWaitForExit(&cache->thread);
    threadClose(&cache->thread);
    for (size_t i = 0; i < sizeof cache->batch / sizeof *cache->batch; ++i)
        cover_clear(&cache->batch[i].image);
    cache->started = false;
}

static bool awaiting_cached_cover(const Browser *b, const Entry *entry) {
    const CachedCovers *cache = &b->cached_covers;
    if (b->view != VIEW_LIBRARY || !*b->cache_dir || !entry->art_key || cache->unavailable) return false;
    for (size_t i = 0; i < sizeof cache->missed / sizeof *cache->missed; ++i)
        if (cache->missed[i] == entry->art_key) return false;
    return true;
}

static bool take_cached_covers(Browser *b, size_t first, size_t end) {
    CachedCovers *cache = &b->cached_covers;
    if (!cache->busy) return false;
    // Load done first: if true, completed includes the final publication.
    const bool done = atomic_load_explicit(&cache->done, memory_order_acquire);
    const unsigned completed = atomic_load_explicit(&cache->completed, memory_order_acquire);
    bool changed = false;
    while (cache->taken < completed) {
        const unsigned n = cache->taken++;
        const size_t i = cache->batch[n].index;
        const uint64_t key = cache->batch[n].key;
        if (cache->epoch != b->cover_worker.epoch || b->view != VIEW_LIBRARY || i >= b->count ||
            b->items[i].art_key != key || (i != b->selected && (i < first || i >= end))) continue;
        Cover *image = &cache->batch[n].image;
        if (image->pixels) {
            forget_disk_miss(cache, key);
            if (publish_cover(b, &b->items[i], image, false)) changed = true;
        } else {
            const CoverSlot *slot = find_cover(b, &b->items[i]);
            if (!slot || !slot->image.pixels)
                cache->missed[cache->next_miss++ % (sizeof cache->missed / sizeof *cache->missed)] = key;
        }
    }
    if (done) {
        cache->busy = false;
        // The last page may have displaced several images. Let the reader
        // reclaim them even if the user remains on this page indefinitely.
        for (size_t i = 0; i < sizeof cache->batch / sizeof *cache->batch; ++i)
            if (cache->batch[i].image.pixels) cache->reclaim = true;
    } else if (cache->epoch != b->cover_worker.epoch || b->view != VIEW_LIBRARY ||
             first != cache->first || end != cache->end ||
             (b->selected!=cache->selected && (b->selected<first || b->selected>=end)))
        atomic_store_explicit(&cache->cancel, true, memory_order_release);
    return changed;
}

static void add_cached_cover(Browser *b, size_t i) {
    CachedCovers *cache = &b->cached_covers;
    const Entry *entry = &b->items[i];
    if (!has_cover_source(entry) || !awaiting_cached_cover(b, entry) || find_cover(b, entry)) return;
    cache->batch[cache->count].index = i;
    cache->batch[cache->count++].key = entry->art_key;
}

static bool update_cached_covers(Browser *b, size_t first, size_t end) {
    CachedCovers *cache = &b->cached_covers;
    if (cache->miss_epoch != b->cover_worker.epoch) {
        memset(cache->missed, 0, sizeof cache->missed);
        cache->miss_epoch = b->cover_worker.epoch;
    }
    const bool changed = take_cached_covers(b, first, end);
    if (cache->busy || cache->unavailable) return changed;
    cache->count = 0;
    if (b->view == VIEW_LIBRARY && b->count && *b->cache_dir) {
        add_cached_cover(b, b->selected);
        for (size_t i = first; i < end && cache->count < sizeof cache->batch / sizeof *cache->batch; ++i)
            if (i != b->selected) add_cached_cover(b, i);
    }
    if ((!cache->count && !cache->reclaim) || !start_cached_covers(cache)) return changed;
    cache->reclaim = false;
    cache->epoch = b->cover_worker.epoch;
    cache->selected = b->selected;
    cache->first = first;
    cache->end = end;
    cache->taken = 0;
    strcpy(cache->dir, b->cache_dir);
    atomic_store_explicit(&cache->cancel, false, memory_order_relaxed);
    atomic_store_explicit(&cache->done, false, memory_order_relaxed);
    atomic_store_explicit(&cache->completed, 0, memory_order_relaxed);
    cache->busy = true;
    ueventSignal(&cache->wake);
    return changed;
}
