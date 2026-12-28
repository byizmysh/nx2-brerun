// SPDX-License-Identifier: GPL-2.0-only
#include "library_cards.h"
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

// Little endian on both host and console. Never persist an application struct.
typedef struct { char magic[8]; uint64_t generation, count, checksum; } Header;
_Static_assert(sizeof(BrCard)==200 && sizeof(Header)==32, "card format v1");
enum { MAX_CARDS=BR_MAX_CARDS };

static uint64_t fingerprint(uint64_t seed, const void *p, size_t n) {
    const unsigned char *data=p;
    while (n--) seed=(seed ^ *data++) * UINT64_C(1099511628211);
    return seed;
}

bool br_card_label(const char *text, size_t limit) {
    const unsigned char *p=(const unsigned char *)text;
    if (!text || !memchr(text,0,limit)) return false;
    while (*p) {
        unsigned c=*p++;
        if (c<32 || c==127) return false;
        if (c<128) continue;
        if (c<194 || c>244) return false;
        unsigned n=c>=240 ? 3 : c>=224 ? 2 : 1;
        if ((c==224 && *p<160) || (c==237 && *p>=160) ||
            (c==240 && *p<144) || (c==244 && *p>=144)) return false;
        while (n--) if ((*p++ & 192)!=128) return false;
    }
    return true;
}

static bool valid(const BrCard *r) {
    return r->id && r->favorite<=1 && r->position<=MAX_CARDS && br_card_label(r->alias,sizeof r->alias) &&
        br_card_label(r->collection,sizeof r->collection);
}

static bool has_order(const BrCard *rows,size_t count) {
    for (size_t i=0;i<count;i++) if (rows[i].position) return true;
    return false;
}

static uint64_t checksum(const Header *h, const BrCard *r) {
    return fingerprint(fingerprint(UINT64_C(14695981039346656037),h,24),r,h->count*sizeof *r);
}

// Keep the two original catalog generations byte-compatible. Each section
// owns an independent pair. A file from another section cannot be replayed.
static const char *const catalogs[]={"library","favorites","switch1","switch2"};
static const char formats[][9]={"BRCARD01","BRFAV001","BRSW1001","BRSW2001"};
static void catalog_path(char path[544], const char *dir,unsigned scope,unsigned slot) {
    snprintf(path,544,"%s/%s-%u.dat",dir,catalogs[scope],slot);
}

// Keep both generations independently readable, even after a power cut.
// Distinguish invalid data (-1) from an unreadable, possibly newer file (-2).
static int load_file(const char *path,unsigned scope,unsigned slot,BrCards *out) {
    struct stat status;
    if (lstat(path,&status)) return errno==ENOENT ? 0 : -2;
    if (!S_ISREG(status.st_mode)) return -2;
    FILE *f=fopen(path,"rb");
    if (!f) return -2;
    Header h={0};
    BrCard *rows=NULL;
    bool header=fread(&h,sizeof h,1,f)==1;
    // A recognized catalog from a different view is not a disposable backup.
    bool unavailable=false;
    for (unsigned i=0;header && i<=BR_SWITCH2;i++)
        if (scope!=i && !memcmp(h.magic,formats[i],8)) unavailable=true;
    bool ok=header && !memcmp(h.magic,formats[scope],8) &&
        h.generation && (h.generation&1)==slot && h.count<=MAX_CARDS;
    if (ok && h.count) {
        rows=malloc(h.count*sizeof *rows);
        unavailable=!rows;
        ok=rows && fread(rows,sizeof *rows,h.count,f)==h.count;
    }
    ok=ok && fgetc(f)==EOF && !ferror(f) && h.checksum==checksum(&h,rows);
    if (ferror(f)) unavailable=true;
    if (fclose(f)) unavailable=true;
    if (unavailable) { free(rows); return -2; }
    for (size_t i=0;ok && i<h.count;i++) ok=valid(&rows[i]) && (!i || rows[i-1].id<rows[i].id);
    if (!ok) { free(rows); return -1; }
    out->rows=rows; out->count=h.count; out->generation=h.generation;
    out->ordered=has_order(rows,h.count);
    return 1;
}

static bool open_catalog(BrCards *cards,const char *path,unsigned scope);

static bool catalog_directory(const char *path) {
    struct stat s;
    return !stat(path,&s) && S_ISDIR(s.st_mode);
}

bool br_cards_open(BrCards *cards, const char *path) {
    if (!path || !*path || strlen(path)>=sizeof cards->dir ||
        (mkdir(path,0777) && (errno!=EEXIST || !catalog_directory(path)))) return false;
    return open_catalog(cards,path,BR_ALL);
}

static bool open_catalog(BrCards *cards,const char *path,unsigned scope) {
    BrCards a={0}, b={0};
    char file[544];
    catalog_path(file,path,scope,0);
    int x=load_file(file,scope,0,&a);
    catalog_path(file,path,scope,1);
    int y=load_file(file,scope,1,&b);
    // Missing media also gives ENOENT for both files. Leave the section unloaded for a retry.
    if (!x && !y && !catalog_directory(path)) return false;
    if ((x<0 && y<=0) || (y<0 && x<=0)) return false;
    if (a.generation>b.generation) { *cards=a; free(b.rows); }
    else { *cards=b; free(a.rows); }
    cards->scope=scope;
    strcpy(cards->dir,path);
    return true;
}

BrCards *br_folder_catalog(BrCards *cards,unsigned scope) {
    if (!cards || cards->scope || scope>BR_SWITCH2) return NULL;
    if (!scope) return cards;
    if (!cards->dir[0]) return NULL;
    BrCards **target=&cards->sections[scope-1];
    if (*target) return *target;
    BrCards *section=calloc(1,sizeof *section);
    if (!section || !open_catalog(section,cards->dir,scope)) { free(section); return NULL; }
    *target=section;
    return section;
}

void br_cards_close(BrCards *cards) {
    for (unsigned i=0;i<BR_SWITCH2;i++) if (cards->sections[i]) {
        free(cards->sections[i]->rows);
        free(cards->sections[i]);
    }
    free(cards->rows);
    *cards=(BrCards){0};
}

static size_t index_for(const BrCards *c, uint64_t id) {
    size_t lo=0, hi=c->count;
    while (lo<hi) {
        size_t mid=lo+(hi-lo)/2;
        if (c->rows[mid].id<id) lo=mid+1; else hi=mid;
    }
    return lo;
}

BrCard br_card_get(const BrCards *c, uint64_t id) {
    size_t i=index_for(c,id);
    return i<c->count && c->rows[i].id==id ? c->rows[i] : (BrCard){.id=id};
}

// Only run on explicit edits. Check both files again immediately before
// publication. Never replace the sole valid backup if the active file was
// damaged, the card changed or a newer catalog appeared since startup.
static bool catalog_current(const BrCards *c) {
    if (!c->generation && !catalog_directory(c->dir)) return false;
    for (unsigned slot=0;slot<2;slot++) {
        char path[544];
        catalog_path(path,c->dir,c->scope,slot);
        BrCards disk={0};
        int rc=load_file(path,c->scope,slot,&disk);
        bool ok;
        if (!c->generation) ok=rc==0;
        else if (slot==(c->generation&1))
            ok=rc==1 && disk.generation==c->generation && disk.count==c->count &&
                (!c->count || !memcmp(disk.rows,c->rows,c->count*sizeof *c->rows));
        else ok=rc!=-2 && disk.generation<c->generation;
        free(disk.rows);
        if (!ok) return false;
    }
    return true;
}

// A stale staging file is disposable. A directory or an unreadable entry is not.
static FILE *card_stage(const char *tmp) {
    struct stat s;
    if (!lstat(tmp,&s)) {
        if (!S_ISREG(s.st_mode) || unlink(tmp)) return NULL;
    } else if (errno!=ENOENT) return NULL;
    int fd=open(tmp,O_CREAT|O_EXCL|O_WRONLY,0600);
    if (fd<0) return NULL;
    FILE *f=fdopen(fd,"wb");
    if (!f) { close(fd); unlink(tmp); }
    return f;
}

static bool card_flush(FILE *f,bool ok) {
    ok=ok && !fflush(f) && !fsync(fileno(f));
    return !fclose(f) && ok;
}

static bool store_catalog(BrCards *c,BrCard *rows,size_t n) {
    Header head={.generation=c->generation+1,.count=n};
    memcpy(head.magic,formats[c->scope],8);
    head.checksum=checksum(&head,rows);
    char path[544];
    unsigned slot=head.generation&1;
    catalog_path(path,c->dir,c->scope,slot);
    char tmp[544];
    snprintf(tmp,sizeof tmp,"%s/%s.part",c->dir,c->scope ? catalogs[c->scope] : "catalog");
    FILE *f=card_stage(tmp);
    if (!f) { free(rows); return false; }
    bool ok=fwrite(&head,sizeof head,1,f)==1 && fwrite(rows,sizeof *rows,n,f)==n;
    ok=card_flush(f,ok);
    BrCards check={0};
    ok=ok && load_file(tmp,c->scope,slot,&check)==1 && check.generation==head.generation && check.count==n &&
        (!n || !memcmp(check.rows,rows,n*sizeof *rows));
    free(check.rows);
    if (ok) ok=catalog_current(c);
    if (ok && rename(tmp,path)) {
        // FAT's rename can refuse replacement. Only the inactive file can be removed.
        struct stat st;
        ok=(errno==EEXIST || errno==EACCES) && !lstat(path,&st) && S_ISREG(st.st_mode) &&
            !unlink(path) && !rename(tmp,path);
    }
    if (!ok) { unlink(tmp); free(rows); return false; }
    free(c->rows); c->rows=rows; c->count=n; c->generation=head.generation;
    c->ordered=has_order(rows,n);
    return true;
}

static bool has_metadata(const BrCard *row) {
    return *row->alias || *row->collection || row->favorite || row->cover || row->position;
}

bool br_card_put(BrCards *c, const BrCard *row) {
    if (!*c->dir || !valid(row) || c->generation==UINT64_MAX) return false;
    if (c->scope && (row->favorite || row->cover || row->alias[0])) return false;
    size_t i=index_for(c,row->id);
    bool exists=i<c->count && c->rows[i].id==row->id;
    bool keep=has_metadata(row);
    if ((!keep && !exists) || (exists && !memcmp(c->rows+i,row,sizeof *row))) return catalog_current(c);
    size_t n=c->count-exists+keep;
    if (n>MAX_CARDS) return false;
    BrCard *rows=calloc(n?n:1,sizeof *rows);
    if (!rows) return false;
    if (i) memcpy(rows,c->rows,i*sizeof *rows);
    if (keep) rows[i]=*row;
    if (c->count>i+exists) memcpy(rows+i+keep,c->rows+i+exists,(c->count-i-exists)*sizeof *rows);
    return store_catalog(c,rows,n);
}

void br_card_strip(IzLibraryEntry *e) {
    if (e->custom_art) e->art_key=e->source_art;
    e->source_art=0; e->custom_art=0; e->alias[0]=0;
    e->favorite=false; e->hidden=false; e->manual_rank=0;
}

void br_card_apply(const BrCards *c, IzLibraryEntry *e) {
    br_card_strip(e);
    const BrCard row=br_card_get(c,e->title_id);
    strcpy(e->alias,row.alias);
    e->favorite=row.favorite;
    e->manual_rank=row.position;
    if (row.cover) {
        e->custom_art=row.cover; e->source_art=e->art_key;
        // Older caches could contain original artwork under a custom key.
        e->art_key=fingerprint(fingerprint(row.cover,"custom-v2",9),&row.id,sizeof row.id) | 1;
    }
}

static void picture_path(char out[544], const char *dir, uint64_t key) {
    snprintf(out,544,"%s/art-%016llx.img",dir,(unsigned long long)key);
}

bool br_card_image(const char *dir, uint64_t key, Cover *out) {
    if (!*dir || !key || strlen(dir)>=512) return false;
    char path[544];
    picture_path(path,dir,key);
    FILE *f=fopen(path,"rb");
    if (!f) return false;
    long n=fseek(f,0,SEEK_END) ? 0 : ftell(f);
    unsigned char *buf=n>0 && n<=COVER_BYTES_LIMIT ? malloc((size_t)n) : NULL;
    bool ok=buf && !fseek(f,0,SEEK_SET) && fread(buf,1,(size_t)n,f)==(size_t)n &&
        fingerprint(UINT64_C(14695981039346656037),buf,n)==key;
    if (fclose(f)) ok=false;
    ok=ok && cover_decode(out,buf,(size_t)n);
    free(buf);
    return ok;
}

static bool art_matches(const char *path,const unsigned char *data,size_t bytes) {
    FILE *f=fopen(path,"rb");
    if (!f) return false;
    unsigned char buffer[4096];
    size_t pos=0;
    while (pos<bytes) {
        size_t n=bytes-pos<sizeof buffer ? bytes-pos : sizeof buffer;
        if (fread(buffer,1,n,f)!=n || memcmp(buffer,data+pos,n)) break;
        pos+=n;
    }
    bool ok=pos==bytes && fgetc(f)==EOF && !ferror(f);
    return !fclose(f) && ok;
}

uint64_t br_card_import(const char *dir, const void *data, size_t n) {
    Cover image={0};
    if (!*dir || strlen(dir)>=512 || !data || !n || n>COVER_BYTES_LIMIT || !cover_decode(&image,data,n)) return 0;
    cover_clear(&image);
    uint64_t key=fingerprint(UINT64_C(14695981039346656037),data,n);
    if (!key) return 0;
    if (br_card_image(dir,key,&image)) { cover_clear(&image); return key; }
    char path[544], tmp[544];
    picture_path(path,dir,key);
    snprintf(tmp,sizeof tmp,"%s/art.part",dir);
    FILE *f=card_stage(tmp);
    if (!f) return 0;
    bool ok=card_flush(f,fwrite(data,1,n,f)==n) && art_matches(tmp,data,n);
    // FAT cannot replace a damaged image by rename. Only move aside the
    // generated image for this exact content key, keeping any existing backup.
    char previous[544];
    snprintf(previous,sizeof previous,"%s/art-%016llx.old",dir,(unsigned long long)key);
    struct stat st;
    bool moved=false;
    if (ok && !lstat(path,&st)) {
        moved=S_ISREG(st.st_mode) && lstat(previous,&st) && errno==ENOENT && !rename(path,previous);
        ok=moved;
    } else if (ok && errno!=ENOENT) ok=false;
    bool published=ok && !rename(tmp,path);
    if (!published) unlink(tmp);
    ok=published && br_card_image(dir,key,&image);
    cover_clear(&image);
    if (moved) {
        if (ok) unlink(previous);
        else if (!published || !unlink(path)) {
            if (lstat(path,&st) && errno==ENOENT) rename(previous,path);
        }
    }
    return ok ? key : 0;
}

bool br_card_code(char out[6], const char *code) {
    if (strlen(code)!=5) return false;
    for (unsigned i=0;i<5;i++) {
        char c=code[i];
        if (c>='a' && c<='z') c-=32;
        if (!(c>='A' && c<='Z') && !(c>='0' && c<='9')) return false;
        out[i]=c;
    }
    out[5]=0;
    return true;
}

static unsigned fold(unsigned c) { return c>='a' && c<='z' ? c-32 : c; }

const char *br_card_lookup_title(const IzLibraryEntry *e) {
    if (e->title[0]) return e->title;
    const char *slash=strrchr(e->name,'/');
    return slash ? slash+1 : e->name;
}

bool br_card_find(char out[6], const char *name, const char *list, size_t size) {
    size_t n=strlen(name);
    if (!n || n>=128 || !list || size>2*1024*1024) return false;
    char unique[6]={0};
    for (size_t pos=0;pos<size;) {
        const char *line=list+pos;
        const char *end=memchr(line,'\n',size-pos);
        size_t len=end ? (size_t)(end-line) : size-pos;
        pos+=len+1;
        if (len && line[len-1]=='\r') len--;
        if (len!=n+8 || memcmp(line+5," = ",3)) continue;
        size_t j=0;
        while (j<n && fold((unsigned char)line[8+j])==fold((unsigned char)name[j])) j++;
        char code[6]={0};
        memcpy(code,line,5);
        char normalized[6];
        if (j!=n || !br_card_code(normalized,code)) continue;
        if (*unique && strcmp(unique,normalized)) return false;
        memcpy(unique,normalized,sizeof unique);
    }
    if (!*unique) return false;
    memcpy(out,unique,sizeof unique);
    return true;
}

static bool contains(const char *text, const char *query) {
    for (;*text;text++) {
        size_t j=0;
        while (query[j] && fold((unsigned char)text[j])==fold((unsigned char)query[j])) j++;
        if (!query[j]) return true;
    }
    return false;
}

static bool in_section(const IzLibraryEntry *e,unsigned scope,bool favorite) {
    const bool second=br_second_generation(e);
    switch (scope) {
        case BR_FAVORITES: return favorite;
        case BR_SWITCH1: return !second && (e->switch1 || (e->title_id>>56)==1);
        case BR_SWITCH2: return second;
        default: return scope==BR_ALL;
    }
}

#include "library_order.inc"

// Filtering is a projection. The full catalog is kept for scanning, storage
// accounting, shortcuts and cache publication, even while the user is searching.
size_t br_card_view(BrCards *cards,IzLibraryEntry *items,size_t n,const BrCardView *view) {
    const unsigned scope=br_folder_scope(*view);
    const BrCards *groups=br_folder_catalog(cards,scope);
    size_t matches=0;
    for (size_t i=0;i<n;++i) {
        IzLibraryEntry *e=items+i;
        br_card_apply(cards,e);
        // Until the first edit the section follows All games. Once customized,
        // new titles follow its ranked games instead of using unrelated ranks.
        if (scope && groups && groups->ordered)
            e->manual_rank=br_card_get(groups,e->title_id).position;
        switch (view->type) {
            case BR_SWITCH1: case BR_SWITCH2: case BR_FAVORITES:
                e->hidden=!in_section(e,view->type,e->favorite);
                break;
            case BR_GROUP: {
                if (!groups || !in_section(e,view->scope,e->favorite)) { e->hidden=true; break; }
                BrCard row=br_card_get(groups,e->title_id);
                e->hidden=!*row.collection || strcmp(row.collection,view->query)!=0;
                break;
            }
            case BR_READY: case BR_ATTENTION: {
                bool blocked=e->incomplete || (e->needs_exefs && !e->switch1) ||
                    (cards->switch1_host && !e->directory && br_second_generation(e));
                e->hidden=!in_section(e,view->scope,e->favorite) || blocked!=(view->type==BR_ATTENTION);
                break;
            }
            case BR_RECENT: {
                // Override only the transient rank. All saved layouts stay intact.
                uint64_t key=br_recent_key(e->name,e->collection ? e->title_id : 0);
                e->manual_rank=0;
                for (unsigned j=0;j<BR_RECENT_CAPACITY && cards->recent.keys[j];j++)
                    if (cards->recent.keys[j]==key) { e->manual_rank=j+1; break; }
                e->hidden=!e->manual_rank;
                break;
            }
            case BR_SEARCH: {
                char id[17];
                snprintf(id,sizeof id,"%016llX",(unsigned long long)e->title_id);
                e->hidden=!contains(e->title,view->query) && !contains(e->alias,view->query) &&
                    !contains(e->name,view->query) && !(e->title_id && contains(id,view->query));
                break;
            }
            default: break;
        }
        if (!e->hidden) ++matches;
    }
    return matches;
}

// entry_order sorts visible entries before the hidden tail.
size_t br_card_visible(const IzLibraryEntry *items,size_t n) {
    size_t lo=0;
    while (lo<n) {
        size_t i=lo+(n-lo)/2;
        if (items[i].hidden) n=i;
        else lo=i+1;
    }
    return lo;
}

static int group_order(const void *x,const void *y) {
    return strcmp(*(const char *const *)x,*(const char *const *)y);
}

size_t br_card_groups(const BrCards *c,const char **names,size_t capacity) {
    if (!names || capacity<c->count) return 0;
    size_t n=0,distinct=0;
    for (size_t i=0;i<c->count;++i)
        if (*c->rows[i].collection) names[n++]=c->rows[i].collection;
    if (n>1) qsort(names,n,sizeof *names,group_order);
    for (size_t i=0;i<n;i++)
        if (!distinct || strcmp(names[distinct-1],names[i])) names[distinct++]=names[i];
    return distinct;
}

void br_group_counts(const BrCards *main,const BrCards *c,const char **names,size_t groups,
                     const IzLibraryEntry *items,size_t count,BrGroupCount *out) {
    if (!groups || groups>BR_MAX_CARDS || c->count>BR_MAX_CARDS) return;
    memset(out,0,groups*sizeof *out);
    uint8_t present[BR_MAX_CARDS/8]={0};
    for (size_t j=0;j<count;j++) {
        if (c->scope && !in_section(items+j,c->scope,c->scope==BR_FAVORITES &&
            br_card_get(main,items[j].title_id).favorite)) continue;
        size_t i=index_for(c,items[j].title_id);
        if (i<c->count && c->rows[i].id==items[j].title_id)
            present[i/8]|=1u<<(i%8);
    }
    for (size_t i=0;i<c->count;i++) {
        const char *name=c->rows[i].collection;
        if (!*name) continue;
        const char **at=bsearch(&name,names,groups,sizeof *names,group_order);
        if (!at) continue;
        out[at-names].total++;
        if (present[i/8]&(1u<<(i%8))) out[at-names].present++;
    }
}

BrGroupStatus br_group_edit(BrCards *c,const char *name,const char *replacement) {
    if (!c || !*c->dir || !c->count || c->count>BR_MAX_CARDS || c->generation==UINT64_MAX ||
        !name || !*name || !br_card_label(replacement,sizeof c->rows->collection)) return BR_GROUP_FAILED;
    if (*replacement && (*replacement==' ' || replacement[strlen(replacement)-1]==' ')) return BR_GROUP_FAILED;
    bool found=false;
    for (size_t i=0;i<c->count;i++) {
        const char *group=c->rows[i].collection;
        if (!strcmp(group,name)) found=true;
        else if (*replacement && !strcmp(group,replacement)) return BR_GROUP_EXISTS;
    }
    if (!found) return BR_GROUP_FAILED;
    if (!strcmp(name,replacement)) return catalog_current(c) ? BR_GROUP_SAVED : BR_GROUP_FAILED;
    BrCard *rows=malloc(c->count*sizeof *rows);
    if (!rows) return BR_GROUP_FAILED;
    size_t n=0;
    for (size_t i=0;i<c->count;i++) {
        BrCard row=c->rows[i];
        if (!strcmp(row.collection,name)) {
            memset(row.collection,0,sizeof row.collection);
            strcpy(row.collection,replacement);
            if (!has_metadata(&row)) continue;
        }
        rows[n++]=row;
    }
    return store_catalog(c,rows,n) ? BR_GROUP_SAVED : BR_GROUP_FAILED;
}
