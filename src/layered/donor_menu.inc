// This snapshot belongs only to the single LayeredFS list worker. No preview,
// launch, recovery, or save operation ever reads the cached rows.
typedef struct {
    uint64_t host, game, excluded, selected;
    int kind, aspace, self, available, strict, limit;
    uint32_t stack, reserve, card;
    unsigned count;
    uint8_t catalog, users, small, services, logo, inserted;
    struct { uint64_t id, stamp; unsigned char event, attributes; } records[512];
} BrMenuKey;

static struct {
    BrMenuKey key;
    uint64_t ids[512];
    char names[512][80];
    LfsStartupUser policies[512];
    int count;
} br_last_list;

static bool br_inventory(BrMenuKey *key) {
    if (!(key->host = lfs_host_title())) return false;
    bool inserted = false;
    if (R_FAILED(nsIsGameCardInserted(&inserted))) return false;
    key->inserted = inserted;
    if (inserted) {
        FsDeviceOperator op;
        FsGameCardHandle card;
        if (R_FAILED(fsOpenDeviceOperator(&op))) return false;
        Result rc = fsDeviceOperatorGetGameCardHandle(&op, &card);
        fsDeviceOperatorClose(&op);
        if (R_FAILED(rc)) return false;
        key->card = card.value;
    }
    for (;;) {
        NsApplicationRecord records[64];
        s32 n = 0;
        if (R_FAILED(nsListApplicationRecord(records, 64, key->count, &n)) || n < 0 || n > 64 ||
            key->count + n > 512) return false;
        if (!n) return key->count != 0;
        for (int i = 0; i < n; ++i) {
            unsigned j = key->count++;
            key->records[j].id = records[i].application_id;
            key->records[j].stamp = records[i].last_updated;
            key->records[j].event = records[i].last_event;
            key->records[j].attributes = records[i].attributes;
        }
    }
}

int lfs_menu_titles(int kind, int aspace, uint64_t game, int self, int available, int strict, uint64_t excluded,
                    uint64_t *ids, char (*names)[80], LfsStartupUser *users, int max, const LfsPreview *preview) {
    if (max < 1 || max > 512 || !ids || !names) return -1;
    BrMenuKey k;
    memset(&k, 0, sizeof k);
    k.game = game; k.excluded = excluded; k.kind = kind; k.aspace = aspace;
    k.self = self; k.available = available; k.strict = strict; k.limit = max;
    k.users = users != NULL;
    if (preview) {
        k.catalog = 1; k.selected = preview->donor; k.stack = preview->requested_stack;
        k.reserve = preview->requested_srs; k.small = preview->native_memory_small;
        k.services = !!preview->services[0]; k.logo = preview->game_logo;
    }
    if (R_FAILED(nsInitialize())) { br_last_list.count = 0; return -1; }
    const bool known = br_inventory(&k);
    nsExit();
    if (known && br_last_list.count > 0 && !memcmp(&k, &br_last_list.key, sizeof k)) {
        int n = br_last_list.count;
        memcpy(ids, br_last_list.ids, n * sizeof *ids);
        memcpy(names, br_last_list.names, n * sizeof *names);
        if (users) memcpy(users, br_last_list.policies, n * sizeof *users);
        return n;
    }
    br_last_list.count = 0;
    int n = lfs_titles(kind, aspace, game, self, available, strict, excluded, ids, names, users, max, preview);
    if (known && n > 0 && n <= max && k.count == (unsigned)lfs_n) {
        for (int i = 0; i < lfs_n; ++i) if (k.records[i].id != lfs_ids[i]) return n;
        memcpy(&br_last_list.key, &k, sizeof k);
        memcpy(br_last_list.ids, ids, n * sizeof *ids);
        memcpy(br_last_list.names, names, n * sizeof *names);
        if (users) memcpy(br_last_list.policies, users, n * sizeof *users);
        br_last_list.count = n;
    }
    return n;
}
