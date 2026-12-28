// SPDX-License-Identifier: GPL-2.0-only
// Isolate review navigation from every cleanup/restore command.
static bool br_review_input(Browser *b,u64 keys) {
    static BrFileReview snapshot;
    BrFileReview *list=b->storage_review;
    if (list && (keys&HidNpadButton_B)) {
        if (list->first_pick) {
            list->first_pick=list->second_pick=0;
            list->pair=BR_PAIR_NONE;
        } else b->storage_review=NULL;
        return true;
    }
    if (!list || keys==HidNpadButton_X) {
        if (!list) {
            br_storage_sources(&snapshot,b->options_game.title_id,b->items,b->count,
                               b->archive_excluded,b->archive_excluded_count);
            snapshot.index_incomplete=snapshot.incomplete;
        }
        b->storage_review=&snapshot;
        b->storage_action=STORAGE_SCAN;
        b->storage_scan=true;
        storage_begin_worker(b);
        return true;
    }
    if (!list->count) return false;
    if (keys==HidNpadButton_Y) {
        br_files_sort(list,(list->sort+1)%BR_FILES_SORTS);
        return true;
    }
    unsigned i=list->cursor;
    if (keys==HidNpadButton_A && i<list->count) {
        const unsigned row=br_review_index(list,i);
        const BrStorageItem *r=&list->rows[row];
        if (row>=list->archive_count || r->incomplete || r->shared || r->split || !r->bytes) return false;
        if (!list->first_pick || list->second_pick || list->first_pick==row+1) {
            list->first_pick=list->first_pick==row+1 ? 0 : row+1;
            list->second_pick=0;
            list->pair=BR_PAIR_NONE;
        } else {
            list->second_pick=row+1;
            list->pair=BR_PAIR_BUSY;
            b->storage_action=STORAGE_SCAN;
            b->storage_scan=true;
            storage_begin_worker(b);
        }
        return true;
    }
    if (keys & grid_up) i=i?i-1:0;
    else if (keys & grid_down) ++i;
    else if (keys==HidNpadButton_L && i>=BR_FILE_PAGE) i-=BR_FILE_PAGE;
    else if (keys==HidNpadButton_R && (i/BR_FILE_PAGE+1)*BR_FILE_PAGE<list->count) i+=BR_FILE_PAGE;
    else return false;
    if (i>=list->count) i=list->count-1;
    if (i==list->cursor) return false;
    list->cursor=i;
    return true;
}
