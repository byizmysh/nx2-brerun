#ifndef IZ_MEMORY_LEARNING_H
#define IZ_MEMORY_LEARNING_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

unsigned iz_learn_begin(const char *self, uint64_t title);
bool iz_learn_stop(void);
void iz_learn_report_seen(uint64_t bytes);
void iz_learn_present_observable(void);
void iz_learn_presented(void);
void iz_learn_physical_refusal(void);
enum { IZ_MAP_MEMORY = 0xd001, IZ_MAP_LIMIT = 0x10801 };
bool iz_map_pending(void);
bool iz_map_allows_trim(void);
void iz_map_result(uint32_t result, uint64_t bytes, uint64_t us);
void iz_map_refusal(uint32_t result, uint64_t bytes);
size_t iz_map_sample(char *out, size_t cap, uint64_t ms, int terminal);
void iz_learn_poll(void);
void iz_learn_sample(unsigned look, bool in_main, uint64_t offset);

#endif
