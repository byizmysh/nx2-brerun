// SPDX-License-Identifier: GPL-2.0-only
// One public title index per batch. Do not send the local library or user labels.
// Keep the original media, existing covers and previously committed results.
static int art_title_order(const void *x,const void *y) {
    const IzLibraryEntry *a=x,*b=y;
    return (a->title_id>b->title_id)-(a->title_id<b->title_id);
}

static void art_batch(BrArtRequest *r,Buffer *buffer,CURL *curl) {
    BrArtBatch *job=r->batch;
    r->status="The card library changed. Reopen BreRun.";
    if (!br_cards_open(&job->catalog,r->dir) || job->catalog.generation!=job->generation) return;
    qsort(job->items,job->count,sizeof *job->items,art_title_order);
    r->status="Could not start the cover download.";
    if (!configure(curl,buffer)) return;
    r->status=NULL;
    char *list=NULL;
    size_t bytes=0;
    for (unsigned i=0;i<job->count && !atomic_load(&r->cancel);) {
        const IzLibraryEntry *first=job->items+i;
        unsigned next=i+1;
        while (next<job->count && job->items[next].title_id==first->title_id) ++next;
        unsigned start=i;
        i=next;
        atomic_store(&job->examined,i);
        if (!first->title_id || first->incomplete || first->directory || !first->title[0]) continue;
        BrCard row=br_card_get(&job->catalog,first->title_id);
        if (row.cover) continue;
        bool skip=false;
        for (unsigned k=start;k<next && !skip;k++) {
            const IzLibraryEntry *e=job->items+k;
            skip=atomic_load(&r->cancel) || e->incomplete || e->custom_art || e->cover_size ||
                strcmp(first->title,e->title) || job->has_cover(job,e);
        }
        if (skip || atomic_load(&r->cancel)) continue;
        if (!list) {
            r->status="Could not read the GameTDB list. Check your connection.";
            if (get(curl,buffer,"https://www.gametdb.com/switchtdb.txt?LANG=EN",2*COVER_BYTES_LIMIT)!=200 ||
                !(bytes=buffer->used) || !(list=malloc(bytes))) break;
            memcpy(list,buffer->bytes,bytes);
            r->status=NULL;
        }
        if (!br_card_find(r->code,first->title,list,bytes)) continue;
        r->result=0;
        r->status=NULL;
        fetch(r,buffer,curl);
        if (atomic_load(&r->cancel)) break;
        if (!r->result) {
            if (r->not_found) { r->status=NULL; continue; }
            break;
        }
        row.cover=r->result;
        if (!br_card_put(&job->catalog,&row)) {
            r->status="Could not save another cover. Check the SD card.";
            break;
        }
        atomic_fetch_add(&job->saved,1);
        r->status=NULL;
    }
    free(list);
}
