// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

// Plus and Minus often arrive in adjacent HID samples. Hold only the leading
// button for one short chord window. Replay a genuine short tap on release.
enum { BR_CHORD_MASK = (1u<<10) | (1u<<11) };
typedef struct {
    uint64_t start, last_masked;
    unsigned pending, blocked, delivered, lock;
} BrChord;

static inline void br_filter_chord(BrChord *key, void *records, int count,
                                   uint64_t now_ms, int captured) {
    if (!records || count<1 || count>32) return;
    uint8_t *p=(uint8_t *)records+8;
    uint64_t buttons;
    __builtin_memcpy(&buttons,p,8);
    const unsigned pair=(unsigned)buttons & BR_CHORD_MASK;
    unsigned send=0;
    int mask_old=1;
    if (!__atomic_exchange_n(&key->lock,1,__ATOMIC_ACQUIRE)) {
        if (captured || pair==BR_CHORD_MASK || key->blocked) {
            key->blocked=pair!=0;
            key->delivered=key->pending=0;
            key->last_masked=now_ms+200;
        } else if (key->delivered) {
            send=pair;
            key->delivered=pair;
        } else if (key->pending) {
            if (pair!=key->pending || now_ms-key->start>=45) {
                send=key->pending;
                key->pending=0;
                key->delivered=pair;
            }
        } else if (pair) {
            key->start=now_ms;
            key->pending=pair;
        }
        mask_old=key->pending || now_ms<key->last_masked;
        __atomic_store_n(&key->lock,0,__ATOMIC_RELEASE);
    }
    buttons=(buttons&~(uint64_t)BR_CHORD_MASK)|send;
    __builtin_memcpy(p,&buttons,8);
    // Older entries in an SDK batch must never replay a consumed shortcut.
    for (int i=1;i<count;++i) {
        uint8_t *q=p+i*40;
        __builtin_memcpy(&buttons,q,8);
        if (mask_old || (buttons&BR_CHORD_MASK)==BR_CHORD_MASK) {
            buttons&=~(uint64_t)BR_CHORD_MASK;
            __builtin_memcpy(q,&buttons,8);
        }
    }
}
