// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "play_tests.h"
#define BR_PLAY_HISTORY 1

typedef struct {
    uint64_t game, host;
    char edition[112];
    unsigned char outcome;
    bool layered;
} BrPlayNote;
typedef struct {
    BrPlayNote rows[BR_TEST_ROWS];
    unsigned count;
    bool loaded;
} BrPlayBook;

// Only consume complete, user-authored rows in the writer's format. A title
// may contain the middle-dot separator, so recognize outcomes from the end.
static inline bool br_play_parse(const char *p, BrPlayNote *item) {
    size_t len=strcspn(p,"\n");
    if (len<48 || len>=BR_TEST_ROW || p[len]!='\n') return false;
    char row[BR_TEST_ROW];
    memcpy(row,p,len);
    row[len]=0;
    if (strspn(row,"0123456789ABCDEF")!=16 || row[16]!='|') return false;
    char *edition=strchr(row+17,'|');
    if (!edition) return false;
    *edition++=0;
    char *host=strchr(edition,'|');
    if (!host || strncmp(host,"|Host ",6)) return false;
    *host=0;
    host+=6;
    if (!*edition || strlen(edition)>=sizeof item->edition ||
        strspn(host,"0123456789ABCDEF")!=16 || strncmp(host+16,"  ·  BreRun ",sizeof "  ·  BreRun "-1)) return false;
    item->game=strtoull(row,NULL,16);
    item->host=strtoull(host,NULL,16);
    if (!item->game || !item->host) return false;
    strcpy(item->edition,edition);
    for (unsigned mode=0;mode<2;mode++) for (unsigned r=1;r<BR_TEST_OUTCOMES;r++) {
        char suffix[64];
        int n=snprintf(suffix,sizeof suffix,"  ·  %s  ·  %s",mode?"LayeredFS":"Direct",br_test_labels[r]);
        if (n>0 && (size_t)n<sizeof suffix && edition-row-18>n && !strcmp(edition-1-n,suffix)) {
            item->layered=mode;
            item->outcome=r;
            return true;
        }
    }
    return false;
}

static inline void br_play_read(BrPlayBook *book,const char *self) {
    char path[704], *data=malloc(BR_TEST_MAX);
    bool active;
    book->count=0;
    book->loaded=data && iz_app_data_path(self,BR_TEST_FILE,path,sizeof path) && br_test_read(path,data,&active);
    if (book->loaded) {
        const char *p=data+sizeof BR_TEST_HEADER-1;
        while (*p && book->count<BR_TEST_ROWS) {
            if (br_play_parse(p,&book->rows[book->count])) ++book->count;
            p=strchr(p,'\n')+1;
        }
    }
    free(data);
}

static inline const BrPlayNote *br_play_latest(const BrPlayBook *book,uint64_t id,bool layered,
        bool switch2,const char *format,const char *version,unsigned revision) {
    if (!id || !book->count || (!revision && (!version || !*version))) return NULL;
    char edition[112],ver[20];
    br_test_field(ver,sizeof ver,version);
    int n=snprintf(edition,sizeof edition,"%s  ·  %s  ·  Library %s (rev %u)",switch2?"Switch 2":"Switch 1",format,ver,revision);
    if (n<=0 || (size_t)n>=sizeof edition) return NULL;
    uint64_t seen[BR_TEST_ROWS];
    unsigned used=0;
    for (unsigned i=0;i<book->count;i++) {
        const BrPlayNote *p=book->rows+i;
        if (p->game!=id || p->layered!=layered || strcmp(p->edition,edition)) continue;
        unsigned h=0;
        while (h<used && seen[h]!=p->host) ++h;
        if (h<used) continue;
        seen[used++]=p->host;
        if (p->outcome>=4 && p->outcome<=6) return p;
    }
    return NULL;
}
