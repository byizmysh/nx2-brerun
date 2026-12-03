#pragma once

enum { IZ_CONTENT_COLUMNS = 3, IZ_CONTENT_PAGE = 6 };

// Stop at row edges; a short final row still has a reachable card.
static inline int iz_content_move(int selected, int count, int horizontal, int vertical) {
    if (count < 1) return 0;
    if (selected < 0) selected = 0;
    if (selected >= count) selected = count - 1;
    if (horizontal < 0 && selected % IZ_CONTENT_COLUMNS) --selected;
    else if (horizontal > 0 && selected % IZ_CONTENT_COLUMNS + 1 < IZ_CONTENT_COLUMNS && selected + 1 < count) ++selected;
    if (vertical < 0 && selected >= IZ_CONTENT_COLUMNS) selected -= IZ_CONTENT_COLUMNS;
    else if (vertical > 0 && (selected / IZ_CONTENT_COLUMNS + 1) * IZ_CONTENT_COLUMNS < count) {
        selected += IZ_CONTENT_COLUMNS;
        if (selected >= count) selected = count - 1;
    }
    return selected;
}
