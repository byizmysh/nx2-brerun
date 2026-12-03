// Producers own a claimed slot until its release CAS publishes the finished
// record. Only the writer releases published slots after a successful sync.
enum { LOG_SLOT_COUNT = 1024, LOG_SLOT_BYTES = 512, LOG_LINK_BITS = 11 };
enum { LOG_LINK_MASK = (1u << LOG_LINK_BITS) - 1, LOG_SLOT_WORDS = LOG_SLOT_COUNT / 64 };
typedef struct {
    u64 ordinal;
    unsigned next, size;
    char bytes[LOG_SLOT_BYTES];
} LogSlot;

static LogSlot log_slots[LOG_SLOT_COUNT];
static u64 log_used[LOG_SLOT_WORDS];
static unsigned log_claim_hint;
static u64 log_ready, log_dropped;
static unsigned log_producers;
static const unsigned log_closed_bit = 1u << 31;

static unsigned log_claim(void) {
    const unsigned start = __atomic_fetch_add(&log_claim_hint, 1, __ATOMIC_RELAXED);
    for (unsigned i = 0; i < LOG_SLOT_WORDS; ++i) {
        const unsigned group = (start + i) % LOG_SLOT_WORDS;
        u64 used = __atomic_load_n(&log_used[group], __ATOMIC_RELAXED);
        for (unsigned attempt = 0; attempt < 2 && ~used; ++attempt) {
            const unsigned bit = __builtin_ctzll(~used);
            if (__atomic_compare_exchange_n(&log_used[group], &used, used | (1ull << bit), false,
                                            __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
                return group * 64 + bit + 1;
        }
    }
    return 0;
}

static void log_release(unsigned id) {
    const unsigned index = id - 1;
    __atomic_fetch_and(&log_used[index / 64], ~(1ull << (index % 64)), __ATOMIC_RELEASE);
}

static u64 log_push(const char *text, size_t size) {
    const unsigned id = log_claim();
    if (!id) return 0;
    LogSlot *slot = &log_slots[id - 1];
    for (size_t i = 0; i < size; ++i) slot->bytes[i] = text[i];
    slot->size = (unsigned)size;
    u64 head = __atomic_load_n(&log_ready, __ATOMIC_RELAXED);
    for (unsigned attempt = 0; attempt < 8; ++attempt) {
        const u64 ordinal = (head >> LOG_LINK_BITS) + 1;
        slot->ordinal = ordinal;
        slot->next = (unsigned)head & LOG_LINK_MASK;
        const u64 next = (ordinal << LOG_LINK_BITS) | id;
        if (__atomic_compare_exchange_n(&log_ready, &head, next, false,
                                        __ATOMIC_ACQ_REL, __ATOMIC_RELAXED))
            return ordinal;
    }
    log_release(id);
    return 0;
}

static u64 log_publish(const char *text, size_t size) {
    if (!size) return 0;
    const unsigned previous = __atomic_fetch_add(&log_producers, 1, __ATOMIC_ACQ_REL);
    u64 ordinal = 0;
    if (!(previous & log_closed_bit)) {
        if (size <= LOG_SLOT_BYTES) ordinal = log_push(text, size);
        if (!ordinal) __atomic_add_fetch(&log_dropped, 1, __ATOMIC_RELAXED);
    }
    __atomic_fetch_sub(&log_producers, 1, __ATOMIC_ACQ_REL);
    return ordinal;
}

static unsigned log_detach(void) {
    // Clearing the links leaves the last publication ordinal in the head.
    // Every push increases that ordinal, so a detached ID cannot cause ABA.
    if (!(__atomic_load_n(&log_ready, __ATOMIC_RELAXED) & LOG_LINK_MASK)) return 0;
    const u64 batch = __atomic_fetch_and(&log_ready, ~(u64)LOG_LINK_MASK, __ATOMIC_ACQ_REL);
    unsigned id = (unsigned)batch & LOG_LINK_MASK, first = 0;
    while (id) {
        LogSlot *slot = &log_slots[id - 1];
        const unsigned next = slot->next;
        slot->next = first;
        first = id;
        id = next;
    }
    return first;
}

static u64 log_latest(void) {
    return __atomic_load_n(&log_ready, __ATOMIC_ACQUIRE) >> LOG_LINK_BITS;
}
