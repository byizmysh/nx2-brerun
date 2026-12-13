#ifndef IZ_LAYERED_LANGUAGE_H
#define IZ_LAYERED_LANGUAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool iz_layered_language_stage_clear(const char *exefs);
const char *iz_layered_stage_game_language(const char *exefs, uint64_t title, uint64_t code, bool verify, bool *saved_language);
bool iz_layered_restore_game_sdk(const char *exefs);
bool iz_layered_return_game_sdk(const char *exefs, const char *claim);
bool iz_layered_language_restore(char *message, size_t size);

#endif
