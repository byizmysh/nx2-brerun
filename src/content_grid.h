#pragma once

enum { IZ_CONTENT_PAGE = 8 };

// Up and Down move one row. Left and Right keep the row on adjacent pages
// when possible. L/R remain available for changing a pack's priority.
static inline int iz_content_move(int selected, int count, int horizontal, int vertical) {
    if (count < 1) return 0;
    if (selected < 0) selected = 0;
    if (selected >= count) selected = count - 1;
    if (vertical < 0) return selected > 0 ? selected - 1 : selected;
    if (vertical > 0) return selected + 1 < count ? selected + 1 : selected;
    if (horizontal < 0 && selected >= IZ_CONTENT_PAGE) return selected - IZ_CONTENT_PAGE;
    if (horizontal > 0 && (selected / IZ_CONTENT_PAGE + 1) * IZ_CONTENT_PAGE < count) {
        const int next = selected + IZ_CONTENT_PAGE;
        return next < count ? next : count - 1;
    }
    return selected;
}
