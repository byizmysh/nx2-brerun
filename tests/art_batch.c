// Real catalog, lookup and commit. Fake transport only.
#include "art_download.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef void CURL;
typedef struct { char *bytes; size_t used,limit; BrArtRequest *request; } Buffer;
static unsigned catalogs,covers;
static int interrupt;
static bool configure(CURL *c,Buffer *buf){(void)c;return !!buf;}
static long get(CURL *c,Buffer *buf,const char *url,size_t limit) {
    (void)c;
    assert(!strcmp(url,"https://www.gametdb.com/switchtdb.txt?LANG=EN") && limit==2*COVER_BYTES_LIMIT);
    ++catalogs;
    if (interrupt==3) return 503;
    buf->bytes="AA123 = First\nAB456 = Second\nCC111 = Third\nAB234 = Bad\nAB235 = Bad\n";
    buf->used=strlen(buf->bytes);
    return 200;
}
static void fetch(BrArtRequest *r,Buffer *buf,CURL *curl) {
    (void)curl;(void)buf;
    ++covers;
    assert(!strcmp(r->code,"AA123") || !strcmp(r->code,"AB456"));
    if (interrupt==1 && !strcmp(r->code,"AB456")) atomic_store(&r->cancel,true);
    if (interrupt==2) {r->status="Network stopped"; return;}
    r->result=0x456;
}
static bool present(const BrArtBatch *job,const IzLibraryEntry *e) {
    (void)job;
    return e->title_id==5;
}
#include "art_batch.inc"

int main(void) {
    for (interrupt=0;interrupt<=4;interrupt++) {
        IzLibraryEntry games[]={
            {.title_id=1,.title="First",.alias="Not used"}, {.title_id=1,.title="First"},
            {.title_id=2,.title="Second"}, {.title_id=3,.title="Third",.custom_art=33},
            {.title_id=4,.title="Third",.cover_size=1}, {.title_id=5,.title="Third"},
            {.title_id=6,.title="Third"}, {.title_id=7,.title="Bad"},
            {.title_id=8,.title="First"}, {.title_id=8,.title="Second"},
            {.title_id=9,.title="First",.incomplete=true}};
        catalogs=covers=0;
        BrArtBatch batch={.count=sizeof games/sizeof *games,.items=games,.has_cover=present};
        BrArtRequest r={.batch=&batch};
        snprintf(r.dir,sizeof r.dir,"catalog%d",interrupt);
        BrCards initial={0};
        assert(br_cards_open(&initial,r.dir));
        assert(br_card_put(&initial,&(BrCard){.id=6,.cover=111}));
        assert(br_card_put(&initial,&(BrCard){.id=1,.favorite=true,.alias="mine"}));
        batch.generation=initial.generation+(interrupt==4);
        br_cards_close(&initial);
        Buffer buf={.request=&r};
        art_batch(&r,&buf,NULL);
        assert(catalogs==(interrupt!=4));
        assert(covers==(interrupt==0||interrupt==1?2:interrupt==2?1:0));
        assert(atomic_load(&batch.saved)==(interrupt==0?2:interrupt==1?1:0));
        br_cards_close(&batch.catalog);
        assert(br_cards_open(&initial,r.dir));
        BrCard one=br_card_get(&initial,1);
        assert(one.favorite && !strcmp(one.alias,"mine") && one.cover==(interrupt<2?0x456:0));
        assert(br_card_get(&initial,2).cover==(interrupt==0?0x456:0));
        assert(br_card_get(&initial,6).cover==111 && !br_card_get(&initial,8).cover);
        br_cards_close(&initial);
    }
    puts("PASS one catalog fetch, cancellation, stale catalog, network failure, ambiguous matches and custom artwork");
}
