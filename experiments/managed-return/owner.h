// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdatomic.h>
#include <stdbool.h>

// One object per session. Its owner outlives all overlay and game threads.
// Only the owner advances shutdown. A renderer may exclusively post a request.
typedef enum {
    BR_UNAVAILABLE, BR_PLAYING, BR_REQUESTED, BR_SAVING,
    BR_JOINING, BR_DRAINING, BR_RELEASING, BR_HANDOFF, BR_RETURNED
} BrPhase;
typedef enum { BR_WAIT, BR_DONE, BR_FAILED } BrProgress;
typedef BrProgress (*BrStep)(void *);
typedef struct {
    BrStep finish_writes;     // Stop accepting work, complete and commit pending writes.
    BrStep join_workers;      // Ask all owned workers to stop and confirm their exit.
    BrStep drain_devices;     // Wait for final output and resource fences.
    BrStep release;           // Release session resources. The owner is still live.
    BrStep next_nro;          // Schedule the library. Caller returns from main.
} BrStopOps;
typedef struct {
    atomic_int phase;
    bool failed;              // Owned by the main loop, never read by the renderer.
    BrStopOps ops;
    void *context;
} BrOwner;

static inline bool br_owner_init(BrOwner *o, BrStopOps ops, void *ctx, bool supported) {
    atomic_init(&o->phase, BR_UNAVAILABLE);
    o->failed=false;
    if (!supported || !ops.finish_writes || !ops.join_workers || !ops.drain_devices ||
        !ops.release || !ops.next_nro) return false;
    o->context=ctx;
    o->ops=ops;
    atomic_store(&o->phase, BR_PLAYING);
    return true;
}

static inline bool br_request_return(BrOwner *o) {
    int expected=BR_PLAYING;
    return atomic_compare_exchange_strong(&o->phase, &expected, BR_REQUESTED);
}

// Called at a frame boundary after releasing the input and presentation locks.
// Each callback must be nonblocking and retryable. A timeout is never success.
static inline BrPhase br_owner_step(BrOwner *o, bool retry) {
    BrPhase phase=atomic_load(&o->phase);
    if (o->failed && !retry) return phase;
    BrStep step;
    switch (phase) {
    case BR_REQUESTED:
        atomic_store(&o->phase, BR_SAVING);
        return BR_SAVING;
    case BR_SAVING: step=o->ops.finish_writes; break;
    case BR_JOINING: step=o->ops.join_workers; break;
    case BR_DRAINING: step=o->ops.drain_devices; break;
    case BR_RELEASING: step=o->ops.release; break;
    case BR_HANDOFF: step=o->ops.next_nro; break;
    default: return phase;
    }
    const BrProgress progress=step(o->context);
    o->failed=progress!=BR_DONE && progress!=BR_WAIT;
    if (progress==BR_DONE) {
        phase=(BrPhase)(phase+1);
        atomic_store(&o->phase, phase);
    }
    return phase;
}
