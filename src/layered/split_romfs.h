// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Shared, zero-based romfs.bin/NN layout and one-time sibling migration.
bool iz_split_directory(const char *path, uint64_t *bytes, unsigned *parts);
bool iz_split_probe(const char *home, uint64_t title, uint64_t *bytes, unsigned *parts);
bool iz_split_stage(const char *home, uint64_t title, uint64_t bytes, unsigned parts, char *error, size_t room);
bool iz_split_pending(void);
// Finish a published directory or undo an interrupted conversion.
bool iz_split_restore(char *error, size_t room);
