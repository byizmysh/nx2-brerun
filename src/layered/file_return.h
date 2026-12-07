#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Filesystem-only recovery of a game left in a donor without a launch record.
#define IZ_RECOVERY_DONOR_OPEN "The previous LayeredFS game is still open. Close it from HOME with X, then retry."
bool iz_layered_import_stage(const char *imported, char target[256]);
bool iz_find_prepared_import(const char *prepared, char imported[256]);
bool iz_return_pending(void);
int iz_return_detect(uint64_t donor); // 1 staged game, 0 ordinary donor, -1 unreadable
uint64_t iz_return_find(void);
bool iz_return_choices(uint64_t donor);
size_t iz_return_count(void);
const char *iz_return_choice(size_t index);
bool iz_return_suggested(void);
void iz_return_clear(void);
bool iz_return_new_home(const char *name, char home[256]);
typedef bool (*IzRestoreExecutables)(const char *exefs, const char *home);
bool iz_return_move_file(const char *from, const char *to);
bool iz_return_retain_file(const char *path, const char *claim, const char *group);
bool iz_return_begin(uint64_t donor, const char *home, bool create, IzRestoreExecutables restore, char *message,
                     size_t size);
bool iz_return_resume(IzRestoreExecutables restore, char *message, size_t size);
