// SPDX-License-Identifier: MIT
#pragma once

// Called by the owner after asking a worker to stop. If it is still busy
// leave both handle and stack intact. Never wait on the presentation thread.
static inline int br_join_worker(Thread *thread) {
    if (R_FAILED(waitSingle(waiterForThread(thread),100000000ULL))) return 0;
    if (R_FAILED(threadWaitForExit(thread))) return 0;
    return R_SUCCEEDED(threadClose(thread));
}

// Single packed-file mailbox. Stop is sticky even if a request is being
// decoded. A reader racing shutdown either gets its result or never submits.
enum { BR_IDLE=0, BR_REQUEST=1, BR_RESULT=2, BR_STOP=4 };
static inline int br_submit_read(volatile u32 *state) {
    u32 idle=BR_IDLE;
    return __atomic_compare_exchange_n(state,&idle,BR_REQUEST,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
}
static inline void br_finish_read(volatile u32 *state) {
    __atomic_fetch_add(state,BR_RESULT-BR_REQUEST,__ATOMIC_RELEASE);
}
static inline void br_consume_read(volatile u32 *state) {
    __atomic_fetch_and(state,BR_STOP,__ATOMIC_RELEASE);
}
static inline void br_stop_reads(volatile u32 *state) {
    __atomic_fetch_or(state,BR_STOP,__ATOMIC_ACQ_REL);
}
