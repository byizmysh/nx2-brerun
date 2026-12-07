#ifndef IZ_GAME_ACCOUNT_H
#define IZ_GAME_ACCOUNT_H
#include "nup.h"
/* -1: unknown; 0: the game selects its own user; 1/2: startup user required. */
int iz_nup_startup_account(const Nup *, const NupPackage *const *, size_t);
int iz_nup_peek_startup_account(NupSource);
int iz_probe_startup_account(const char *);
extern int iz_game_startup_account;
#endif
