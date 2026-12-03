static Mutex flush_lock;
static u64 log_written_through;
static bool log_sync_pending;
static const char log_gap[] = "\n[log] earlier messages were lost when the log buffer filled.\n";
static size_t log_gap_offset = sizeof log_gap - 1;

static void flush(void) {
    mutexLock(&flush_lock);
    const u64 in = __atomic_load_n(&ring_in, __ATOMIC_SEQ_CST);
    if (in - ring_out > RING) {
        ring_out = in - RING;
        if (log_gap_offset == sizeof log_gap - 1) log_gap_offset = 0;
    }
    if (in == ring_out && log_gap_offset == sizeof log_gap - 1 && !log_sync_pending) {
        mutexUnlock(&flush_lock);
        return;
    }
    const int fd = open(NX2_F("log.txt"), O_WRONLY | O_CREAT | O_APPEND, 0666);
    if (fd < 0) {
        __atomic_store_n(&log_io_unavailable, 1, __ATOMIC_RELEASE);
        mutexUnlock(&flush_lock);
        return;
    }

    bool ok = true;
    while (log_gap_offset < sizeof log_gap - 1) {
        const ssize_t sent = write(fd, log_gap + log_gap_offset, sizeof log_gap - 1 - log_gap_offset);
        if (sent <= 0) {
            ok = false;
            break;
        }
        log_gap_offset += (size_t)sent;
        log_sync_pending = true;
    }
    while (ok && ring_out < in) {
        const size_t at = ring_out & (RING - 1);
        const size_t len = in - ring_out < RING - at ? in - ring_out : RING - at;
        const ssize_t sent = write(fd, ring + at, len);
        if (sent <= 0) {
            ok = false;
            break;
        }
        ring_out += (u64)sent;
        log_written_through = ring_out;
        log_sync_pending = true;
    }

    // Keep accepted bytes out of subsequent writes even when their first sync fails.
    const bool synced = !log_sync_pending || fsync(fd) == 0;
    const bool closed = close(fd) == 0;
    if (synced && closed && log_sync_pending) {
        log_sync_pending = false;
        __atomic_store_n(&flushed, log_written_through, __ATOMIC_RELEASE);
    }
    __atomic_store_n(&log_io_unavailable, !ok || !synced || !closed, __ATOMIC_RELEASE);
    mutexUnlock(&flush_lock);
}
