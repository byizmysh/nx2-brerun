#include "install_layout.h"

// A private snapshot keeps artwork reads and SD writes off the UI thread.
// Never prune using search results, partial scans, or one-game shortcut scans.
typedef struct {
    Thread thread;
    atomic_bool cancel, done;
    bool enabled, notify, prune;
    Entry *items;
    size_t count;
    char cache[512], keys[512];
    BrHbResult result;
} BrHbWorker;

static bool hb_art(void *ctx,size_t index,Cover *out) {
    BrHbWorker *work=ctx;
    const Entry *game=work->items+index;
    char path[512];
    return iz_library_cover_read(work->cache,game->art_key,out) ||
        (join_path(path,sd_root,game->name) && read_game_cover(work->keys,game,path,out));
}

static void hb_run(void *ctx) {
    BrHbWorker *w=ctx;
    BrHbCard *cards=w->count ? calloc(w->count,sizeof *cards) : NULL;
    if (w->count && !cards) w->result.errors++;
    else {
        size_t n=0;
        for (size_t i=0;i<w->count && !atomic_load(&w->cancel);i++) {
            const Entry *game=w->items+i;
            if (!game_option_available(game,GAME_OPTION_IZ2S)) continue;
            describe_shortcut(game,&cards[n].game);
            cards[n].index=i;
            cards[n++].art=game->art_key;
        }
        w->result=br_hb_sync(cards,n,w->enabled,w->prune,w->notify,hb_art,w,&w->cancel);
        free(cards);
    }
    atomic_store(&w->done,true);
}

static void hb_join(BrHbWorker **slot) {
    BrHbWorker *w=*slot;
    if (!w) return;
    atomic_store(&w->cancel,true);
    threadWaitForExit(&w->thread);
    threadClose(&w->thread);
    free(w->items);
    free(w);
    *slot=NULL;
}

static bool hb_begin(BrHbWorker **slot,const Browser *b,bool notify) {
    BrHbWorker *w=calloc(1,sizeof *w);
    if (!w) return false;
    w->enabled=b->original_global_settings.hb_all;
    w->notify=notify;
    w->prune=!w->enabled || !br_library_extra_missing();
    if (w->enabled && b->count) {
        w->items=calloc(b->count,sizeof *w->items);
        if (!w->items) { free(w); return false; }
        memcpy(w->items,b->items,b->count*sizeof *w->items);
        w->count=b->count;
        strcpy(w->cache,b->cache_dir);
        strcpy(w->keys,b->switch_keys);
    }
    atomic_init(&w->done,false);
    atomic_init(&w->cancel,false);
    Result rc=threadCreate(&w->thread,hb_run,w,NULL,0x100000,0x35,-2);
    if (R_SUCCEEDED(rc)) {
        rc=threadStart(&w->thread);
        if (R_FAILED(rc)) threadClose(&w->thread);
    }
    if (R_FAILED(rc)) { free(w->items); free(w); return false; }
    *slot=w;
    return true;
}

static bool hb_finish(BrHbWorker **slot,Browser *b) {
    BrHbWorker *w=*slot;
    if (!w || !atomic_load(&w->done)) return false;
    const BrHbResult result=w->result;
    bool report=w->notify || result.errors;
    hb_join(slot);
    if (report) {
        char msg[160];
        if (result.errors) snprintf(msg,sizeof msg,"hbmenu sync incomplete. Check free space and shortcut files on microSD.");
        else snprintf(msg,sizeof msg,"hbmenu  ·  %u games  ·  %u removed  ·  %u skipped",
            (unsigned)(result.published+result.unchanged),(unsigned)result.removed,(unsigned)result.skipped);
        notice(b,msg);
    }
    return report;
}
