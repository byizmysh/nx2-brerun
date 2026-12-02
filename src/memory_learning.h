#ifndef IZ_MEMORY_LEARNING_H
#define IZ_MEMORY_LEARNING_H

#include <stdbool.h>
#include <stdint.h>

unsigned iz_learn_begin(const char *self, uint64_t title);
bool iz_learn_stop(void);
void iz_learn_report_seen(uint64_t bytes);
void iz_learn_present_observable(void);
void iz_learn_presented(void);
void iz_learn_physical_refusal(void);
void iz_learn_poll(void);
void iz_learn_sample(unsigned look, bool in_main, uint64_t offset);

#endif
