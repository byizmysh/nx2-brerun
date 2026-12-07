// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <assert.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int Service;
typedef unsigned Result;
typedef pthread_mutex_t Mutex;
static inline void mutexLock(Mutex *p) { assert(pthread_mutex_lock(p) == 0); }
static inline void mutexUnlock(Mutex *p) { assert(pthread_mutex_unlock(p) == 0); }
static inline void svcSleepThread(uint64_t ns) { (void)ns; }
Result smGetService(Service *, const char *);
