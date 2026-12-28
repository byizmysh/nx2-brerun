// SPDX-License-Identifier: GPL-2.0-only
// This worker only observes the host and recovery state. All restores, dialogs
// and user actions stay on the controller thread after the probe has joined.
typedef struct {
    LfsSupport support;
    const char *owner;
    uint64_t donor, service_ns, records_ns;
    bool restore, blocked;
    atomic_bool checked_service;
} StartupProbe;

static void startup_probe(void *arg) {
    StartupProbe *p=arg;
    const uint64_t start=armGetSystemTick();
    lfs_support(&p->support);
    const uint64_t service=armGetSystemTick();
    p->service_ns=armTicksToNs(service-start);
    atomic_store(&p->checked_service,true);
    p->owner=lfs_external_recovery_notice();
    if (!p->owner) {
        const bool pending=lfs_in_place();
        // lfs_in_place already includes file-return and split records. File
        // and language recovery must still work if LayeredFS is unavailable.
        p->restore=(p->support.usable ? pending : iz_return_pending()) || lfs_language_pending();
        p->blocked=!p->restore && pending;
        if (!p->restore && !p->blocked && p->support.usable) p->donor=iz_return_find();
    }
    p->records_ns=armTicksToNs(armGetSystemTick()-service);
}

static bool start_probe(StartupProbe *p, Thread *worker) {
    atomic_init(&p->checked_service,false);
    if (R_SUCCEEDED(threadCreate(worker,startup_probe,p,NULL,0x18000,0x30,-2))) {
        if (R_SUCCEEDED(threadStart(worker))) return true;
        threadClose(worker);
    }
    startup_probe(p);
    return false;
}
