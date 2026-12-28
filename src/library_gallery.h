// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stddef.h>

enum { BR_GALLERY_COLUMNS=8, BR_GALLERY_ROWS=2, BR_GALLERY_PAGE=BR_GALLERY_COLUMNS*BR_GALLERY_ROWS };

static inline size_t br_gallery_first(size_t index) {
    return index-index%BR_GALLERY_PAGE;
}

static inline size_t br_gallery_columns(size_t count) {
    return count>8 && count<=14 ? (count+1)/2 : BR_GALLERY_COLUMNS;
}

enum { BR_FOCUS_PAGE=9 };
static inline size_t br_focus_move(size_t index,size_t count,int horizontal,int vertical) {
    if (!count) return 0;
    if (index>=count) return count-1;
    if (horizontal) return horizontal<0 ? (index?index-1:0) : (index+1<count?index+1:index);
    if (vertical<-1 && index>=BR_FOCUS_PAGE) return index-BR_FOCUS_PAGE;
    if (vertical>1 && index/BR_FOCUS_PAGE<(count-1)/BR_FOCUS_PAGE)
        return count-index>BR_FOCUS_PAGE ? index+BR_FOCUS_PAGE : count-1;
    return index;
}

// Left/right follow reading order. Up/down keep the column. Shoulders
// move a whole page, including when the final page has only one row.
static inline size_t br_gallery_move(size_t index,size_t count,int horizontal,int vertical) {
    if (!count) return 0;
    if (index>=count) return count-1;
    if (horizontal) return horizontal<0 ? (index ? index-1 : 0) : (index+1<count ? index+1 : index);
    if (!vertical) return index;
    const size_t first=br_gallery_first(index);
    const size_t shown=count-first<BR_GALLERY_PAGE?count-first:BR_GALLERY_PAGE;
    const size_t local=index-first;
    if (vertical<-1) return first?index-BR_GALLERY_PAGE:index;
    if (vertical>1) {
        if (count-first<=BR_GALLERY_PAGE) return index;
        return count-index<=BR_GALLERY_PAGE?count-1:index+BR_GALLERY_PAGE;
    }
    const size_t cols=br_gallery_columns(shown);
    if (vertical<0) {
        if (local>=cols) return index-cols;
        return first?index-BR_GALLERY_COLUMNS:index;
    }
    if (local<cols && shown>cols)
        return local+cols<shown?index+cols:first+shown-1;
    // Crossing a page boundary always lands on its first row, even when
    // that page has fewer columns. The shoulder buttons keep their page offset.
    if (shown==count-first) return index;
    const size_t next=first+shown;
    const size_t remaining=count-next;
    const size_t next_cols=remaining<BR_GALLERY_COLUMNS?remaining:br_gallery_columns(remaining);
    const size_t column=local%cols;
    return next+(column<next_cols?column:next_cols-1);
}
