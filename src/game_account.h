#ifndef IZ_GAME_ACCOUNT_H
#define IZ_GAME_ACCOUNT_H
#include "nup.h"
/* -1: unknown; 0: the game selects its own user; 1/2: startup user required. */
int iz_nup_startup_account(const Nup *, const NupPackage *const *, size_t);
int iz_nup_peek_startup_account(NupSource);
int iz_probe_startup_account(const char *);
extern int iz_game_startup_account;
#include "device_quota.h"
typedef struct { int64_t data, journal; BrDeviceQuota device; } IzDirectCapacity;
extern IzDirectCapacity iz_direct_capacity;
IzDirectCapacity iz_nup_control(const Nup *, const NupPackage *const *, size_t, uint32_t *languages);
IzDirectCapacity iz_nup_capacity(const Nup *, const NupPackage *const *, size_t);
static inline IzDirectCapacity iz_nacp_capacity(const unsigned char sizes[16]) {
    const uint64_t data = iz_le64(sizes), journal = iz_le64(sizes + 8);
    if (data > INT64_MAX || journal > INT64_MAX - data) return (IzDirectCapacity){0};
    return (IzDirectCapacity){.data=(int64_t)data, .journal=(int64_t)journal};
}
#endif
