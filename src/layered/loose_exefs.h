// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>

bool iz_loose_game_dir(const char *home, uint64_t title);
// A negative result means the layout is unsafe. Otherwise return the number
// of missing subsdk markers planned (preview) or added (launch).
int iz_loose_subsdk(const char *home, uint64_t title, bool launch);
