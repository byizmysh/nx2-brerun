// SPDX-License-Identifier: GPL-2.0-only
// Build one movable row for all copies of a title. The original library and
// active filter remain untouched until the whole new order is on disk.
static int location_id(const void *pa,const void *pb) {
    const BrCardLocation *a=pa,*b=pb;
    if (a->id!=b->id) return a->id<b->id ? -1 : 1;
    return (a->index>b->index)-(a->index<b->index);
}
static int location_index(const void *pa,const void *pb) {
    const BrCardLocation *a=pa,*b=pb;
    return (a->index>b->index)-(a->index<b->index);
}

void br_card_order_end(BrCardOrder *order) {
    free(order->rows);
    *order=(BrCardOrder){0};
}

bool br_card_order_begin(BrCardOrder *order,const IzLibraryEntry *items,size_t count,size_t selected) {
    if (!order || order->rows || !items || selected>=count || count>MAX_CARDS || !items[selected].title_id) return false;
    BrCardLocation *rows=malloc(count*sizeof *rows);
    if (!rows) return false;
    size_t n=0;
    for (size_t i=0;i<count;i++) {
        if (items[i].hidden) { free(rows); return false; }
        if (items[i].title_id) rows[n++]=(BrCardLocation){items[i].title_id,i};
    }
    qsort(rows,n,sizeof *rows,location_id);
    size_t unique=0;
    for (size_t i=0;i<n;++i)
        if (!unique || rows[unique-1].id!=rows[i].id) rows[unique++]=rows[i];
    qsort(rows,unique,sizeof *rows,location_index);
    for (size_t i=0;i<unique;i++) if (rows[i].id==items[selected].title_id) {
        *order=(BrCardOrder){.rows=rows,.count=unique,.cursor=i,.visible_count=count};
        return true;
    }
    free(rows);
    return false;
}

void br_card_order_move(BrCardOrder *order,size_t at) {
    size_t from=order->cursor;
    if (from>=order->count || at>=order->count || at==from) return;
    BrCardLocation *rows=order->rows, moved=rows[from];
    if (at<from) memmove(rows+at+1,rows+at,(from-at)*sizeof *rows);
    else memmove(rows+from,rows+from+1,(at-from)*sizeof *rows);
    rows[at]=moved;
    order->cursor=at;
}

// Merge the draft by Title ID. Keep entries for temporarily missing games
// and all card decorations. One write, one verification and one publication.
bool br_card_order_save(BrCards *c,const BrCardOrder *order) {
    if (!c || !*c->dir || c->generation==UINT64_MAX || c->count>MAX_CARDS) return false;
    size_t count=order ? order->count : 0;
    if (order && (!order->rows || !count || count>MAX_CARDS)) return false;
    BrCardLocation *ranks=count ? malloc(count*sizeof *ranks) : NULL;
    if (count && !ranks) return false;
    for (size_t i=0;i<count;i++) ranks[i]=(BrCardLocation){order->rows[i].id,i};
    if (count) qsort(ranks,count,sizeof *ranks,location_id);
    for (size_t i=0;i<count;i++) if (!ranks[i].id || (i && ranks[i].id==ranks[i-1].id)) {
        free(ranks);
        return false;
    }
    BrCard *rows=calloc(c->count+count+1,sizeof *rows);
    // Keep hidden titles in their old slots. Record the row indices to fill
    // in draft order once all reserved positions are known.
    uint16_t *pending=count ? malloc((c->count+count)*sizeof *pending) : NULL;
    uint8_t reserved[(MAX_CARDS+7)/8]={0};
    if (!rows || (count && !pending)) { free(rows); free(ranks); free(pending); return false; }
    size_t a=0,b=0,n=0,assign=count;
    while (a<c->count || b<count) {
        BrCard row;
        if (a<c->count && (b==count || c->rows[a].id<=ranks[b].id)) row=c->rows[a++];
        else row=(BrCard){.id=ranks[b].id};
        if (b<count && row.id==ranks[b].id) pending[ranks[b++].index]=n;
        else {
            if (!order) row.position=0;
            if (!has_metadata(&row)) continue;
            if (row.position) {
                unsigned slot=row.position-1;
                if (slot>=MAX_CARDS) { free(rows); free(ranks); free(pending); return false; }
                // Older catalogs can already contain tied hidden ranks.
                if (reserved[slot/8] & (1u<<(slot%8))) pending[assign++]=n;
                else reserved[slot/8]|=1u<<(slot%8);
            }
        }
        rows[n++]=row;
    }
    free(ranks);
    if (n>MAX_CARDS) { free(rows); free(pending); return false; }
    // Each pending or reserved slot belongs to a distinct row among the n.
    for (size_t i=0,slot=0;i<assign;i++) {
        while (reserved[slot/8] & (1u<<(slot%8))) slot++;
        rows[pending[i]].position=++slot;
    }
    free(pending);
    if (n==c->count && (!n || !memcmp(c->rows,rows,n*sizeof *rows))) {
        free(rows);
        return catalog_current(c);
    }
    return store_catalog(c,rows,n);
}

// Filtered catalogs have their own ranks. Only accept the complete visible
// prefix of an actual permanent view, never an arbitrary search result.
bool br_order_for_view(BrCards *main,BrCardOrder *order,unsigned scope,
                       const IzLibraryEntry *items,size_t count,size_t selected) {
    if (!main || !items || scope>BR_SWITCH2 || selected>=count) return false;
    size_t shown=br_card_visible(items,count);
    if (shown>MAX_CARDS || selected>=shown) return false;
    for (size_t i=0;i<count;i++) {
        const bool favorite=scope==BR_FAVORITES && br_card_get(main,items[i].title_id).favorite;
        const bool visible=in_section(items+i,scope,favorite);
        if (visible!=(i<shown) || items[i].hidden==visible) return false;
    }
    BrCards *catalog=br_folder_catalog(main,scope);
    if (!catalog) return false;
    // A read failure may have shown All games ranks before this section recovered.
    if (scope && catalog->ordered) {
        for (size_t i=0;i<shown;i++)
            if (items[i].manual_rank!=br_card_get(catalog,items[i].title_id).position) return false;
    }
    if (!br_card_order_begin(order,items,shown,selected)) return false;
    order->scope=scope;
    order->generation=main->generation;
    order->section_generation=catalog->generation;
    return true;
}

bool br_commit_view_order(BrCards *main,const BrCardOrder *order,bool reset) {
    if (!main || !order || !order->rows || !order->count || main->generation!=order->generation)
        return false;
    BrCards *catalog=br_loaded_folders(main,order->scope);
    if (!catalog || catalog->generation!=order->section_generation) return false;
    // A changed main catalog may have a different set of favorites.
    if (order->scope && !catalog_current(main)) return false;
    return br_card_order_save(catalog,reset ? NULL : order);
}
