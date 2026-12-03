#include <string.h>

static Mutex flush_lock;
static unsigned log_first, log_batch_after;
static u64 log_batch_through, log_batch_drops, log_reported_drops;
static char log_batch[256 * 1024];
static size_t log_batch_size, log_batch_sent, log_batch_synced;
static const char log_gap[] = "\n[log] some messages were dropped before they could be queued.\n";

static void log_stage_batch(void) {
    if (!log_first) log_first = log_detach();
    log_batch_drops = __atomic_load_n(&log_dropped, __ATOMIC_ACQUIRE);
    if (log_batch_drops != log_reported_drops) {
        memcpy(log_batch, log_gap, sizeof log_gap - 1);
        log_batch_size = sizeof log_gap - 1;
    }

    log_batch_after = log_first;
    log_batch_through = 0;
    while (log_batch_after) {
        const LogSlot *slot = &log_slots[log_batch_after - 1];
        if (slot->size > sizeof log_batch - log_batch_size) break;
        memcpy(log_batch + log_batch_size, slot->bytes, slot->size);
        log_batch_size += slot->size;
        log_batch_through = slot->ordinal;
        log_batch_after = slot->next;
    }
}

static void log_finish_batch(void) {
    while (log_first != log_batch_after) {
        const unsigned id = log_first;
        log_first = log_slots[id - 1].next;
        log_release(id);
    }
    if (log_batch_through)
        __atomic_store_n(&flushed, log_batch_through, __ATOMIC_RELEASE);
    log_reported_drops = log_batch_drops;
    log_batch_size = log_batch_sent = log_batch_synced = 0;
}

static bool flush(void) {
    mutexLock(&flush_lock);
    if (!log_batch_size) log_stage_batch();
    if (!log_batch_size) {
        mutexUnlock(&flush_lock);
        return true;
    }
    const int fd = open(NX2_F("log.txt"), O_WRONLY | O_CREAT | O_APPEND, 0666);
    if (fd < 0) {
        __atomic_store_n(&log_io_unavailable, 1, __ATOMIC_RELEASE);
        mutexUnlock(&flush_lock);
        return false;
    }

    bool ok = true;
    for (unsigned attempt = 0; attempt < 16 && log_batch_sent < log_batch_size; ++attempt) {
        const ssize_t sent = write(fd, log_batch + log_batch_sent, log_batch_size - log_batch_sent);
        if (sent <= 0) {
            ok = false;
            break;
        }
        log_batch_sent += (size_t)sent;
    }
    // A failed sync leaves the accepted offset intact for the next open of this file.
    const bool synced = log_batch_sent == log_batch_synced || fsync(fd) == 0;
    const bool closed = close(fd) == 0;
    if (synced && closed) {
        log_batch_synced = log_batch_sent;
        if (log_batch_size == log_batch_synced) log_finish_batch();
    }
    __atomic_store_n(&log_io_unavailable, !ok || !synced || !closed, __ATOMIC_RELEASE);
    const bool idle = !log_batch_size && !log_first &&
        log_latest() == __atomic_load_n(&flushed, __ATOMIC_ACQUIRE) &&
        log_reported_drops == __atomic_load_n(&log_dropped, __ATOMIC_ACQUIRE);
    mutexUnlock(&flush_lock);
    return idle;
}

static void log_drain(void) {
    __atomic_fetch_or(&log_producers, log_closed_bit, __ATOMIC_ACQ_REL);
    for (unsigned attempt = 0; attempt < 8; ++attempt) {
        const unsigned active = __atomic_load_n(&log_producers, __ATOMIC_ACQUIRE) & ~log_closed_bit;
        if (flush() && !active) return;
        if (attempt < 7) svcSleepThread(5000000);
    }
}
