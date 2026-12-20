// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stddef.h>

// List pages use the same eight visible covers as the grid. The selected
// library index (also used by focus recovery and filters) stays authoritative.
static inline size_t br_list_first(size_t index,size_t page) {
    return page ? index-index%page : 0;
}
static inline size_t br_list_step(size_t index,size_t count,size_t page,int horizontal,int vertical) {
    if (!count) return 0;
    if (index>=count) return count-1;
    if (!horizontal && !vertical) return index;
    int direction=horizontal ? horizontal : vertical;
    size_t step=horizontal || vertical>1 || vertical< -1 ? page : 1;
    return direction<0 ? (step>index ? 0 : index-step) : (step>count-1-index ? count-1 : index+step);
}
