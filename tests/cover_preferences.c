// Exercise the actual fallback order with a deterministic offline transport.
#include <stdio.h>
#include <errno.h>
#include <string.h>
static const char *read_error;
static FILE *preferences_fopen(const char *path,const char *mode) {
    if (read_error && !strcmp(path,read_error) && !strcmp(mode,"rb")) { errno=EIO; return NULL; }
    return fopen(path,mode);
}
#define fopen preferences_fopen
#include "art_download.h"
#undef fopen
#include "library_list.h"
#include <assert.h>
static bool flip_layout,fail_publish,replace_while_staging;
static unsigned writes;
extern ssize_t __real_write(int,const void *,size_t);
ssize_t __wrap_write(int fd,const void *data,size_t size) {
    ++writes;
    if (replace_while_staging && size==BR_SCOPE_BYTES) {
        replace_while_staging=false;
        assert(!rename("scoped/incoming","scoped/display.cfg"));
    }
    if (flip_layout && (size==12 || size==BR_VIEW_BYTES || size==BR_LAYOUT_BYTES || size==BR_SCOPE_BYTES || size==BR_THEME_BYTES)) {
        unsigned char changed[BR_THEME_BYTES];
        memcpy(changed,data,size);
        if (size==BR_THEME_BYTES) {
            changed[BR_SCOPE_BYTES]=BR_CONTRAST;
            changed[BR_SCOPE_BYTES+1]=255-BR_CONTRAST;
        } else if (size==BR_SCOPE_BYTES) {
            changed[BR_LAYOUT_BYTES]=BR_SWITCH1;
            changed[BR_LAYOUT_BYTES+1]=255-BR_SWITCH1;
        } else if (size==BR_LAYOUT_BYTES) {
            changed[BR_VIEW_BYTES+2]=BR_GRID;
            changed[BR_VIEW_BYTES+3]=255-BR_GRID;
        } else {
            changed[9]^=4;
            changed[11]^=4;
        }
        return __real_write(fd,changed,size);
    }
    return __real_write(fd,data,size);
}
extern int __real_rename(const char *,const char *);
int __wrap_rename(const char *from,const char *to) {
    if (fail_publish && (!strcmp(from,"scoped/display.cfg.tmp") || !strcmp(from,"cards/display.cfg.tmp") || !strcmp(from,"layouts/display.cfg.tmp"))) { errno=EIO; return -1; }
    return __real_rename(from,to);
}
typedef void CURL;
typedef struct { char *bytes; size_t used; } Buffer;
static unsigned calls, imports, cancel_at;
static long responses[9];
static char urls[9][192];
static bool configure(CURL *c,Buffer *b) { return c && b; }
static long get(CURL *c,Buffer *b,const char *url,size_t bound) {
    assert(c && b && bound==COVER_BYTES_LIMIT && calls<9);
    assert(strlen(url)<sizeof urls[0]);
    strcpy(urls[calls],url);
    if (cancel_at==calls+1) return 0;
    return responses[calls++];
}
static uint64_t fake_import(const char *dir,const void *data,size_t bytes) {
    assert(!strcmp(dir,"cards") && bytes==1 && data);
    return ++imports;
}
#define br_card_import fake_import
#include "cover_fetch.inc"
#undef br_card_import
static void run(BrArtRequest *r) {
    calls=imports=0;
    Buffer b={.bytes="I",.used=1};
    fetch(r,&b,&b);
}
static void filtered_layouts(void) {
    assert(!mkdir("layouts",0700));
    BrLibraryPrefs p={0};
    for (unsigned all=0;all<2;all++) {
        p.list=all;
        for (unsigned v=BR_FAVORITES;v<=BR_GROUP;v++) {
            assert(br_layout_override(&p,v)==BR_INHERIT && br_list_for_view(&p,v)==all);
            br_layout_step(&p,v,true);
            assert(br_list_for_view(&p,v) && br_layout_override(&p,v)==BR_LIST);
            br_layout_step(&p,v,true);
            assert(!br_list_for_view(&p,v) && br_layout_override(&p,v)==BR_GRID);
            for (unsigned i=BR_ALL;i<=BR_GROUP;i++)
                if (i!=v) assert(br_list_for_view(&p,i)==all);
            br_layout_step(&p,v,true);
            assert(!br_custom_layouts(&p));
        }
    }
    br_layout_step(&p,BR_ALL,true);
    assert(!p.list);
    br_layout_step(&p,BR_FAVORITES,true);
    br_layout_step(&p,BR_GROUP,false);
    br_layout_step(&p,BR_SEARCH,true);
    br_layout_step(&p,BR_SWITCH1,true);
    assert(br_preferences_save("layouts",p));
    BrLibraryPrefs saved=br_preferences_load("layouts");
    assert(br_preferences_equal(&p,&saved) && !saved.remember);
    assert(!saved.last.type && !*saved.last.query);
    br_layout_step(&p,BR_ALL,false);
    assert(p.list && br_list_for_view(&p,BR_SWITCH2) && !br_list_for_view(&p,BR_GROUP));
    flip_layout=true;
    assert(!br_preferences_save("layouts",p));
    flip_layout=false;
    BrLibraryPrefs after=br_preferences_load("layouts");
    assert(br_preferences_equal(&after,&saved));
    p.remember=true;
    br_preferences_track(&p,&(BrCardView){BR_GROUP,"Share"});
    assert(br_preferences_save("layouts",p));
    unsigned before=writes;
    assert(br_remember_view("layouts",&p,&(BrCardView){BR_SEARCH,"private search terms"}));
    assert(writes==before && !strcmp(p.last.query,"Share"));
    after=br_preferences_load("layouts");
    assert(br_preferences_equal(&after,&p));
    unsigned char raw[BR_LAYOUT_BYTES];
    FILE *f=fopen("layouts/display.cfg","rb");
    assert(f && fread(raw,1,sizeof raw,f)==sizeof raw && fgetc(f)==EOF && !fclose(f));
    assert(!memcmp(raw,"BRVIEW03",8));
    assert(raw[12]==5 && raw[BR_VIEW_BYTES+10]==BR_GRID && raw[BR_VIEW_BYTES+8]==BR_LIST);
    // A previous file survives a power cut between publication and cleanup.
    assert(br_preferences_save("layouts",saved));
    assert(!rename("layouts/display.cfg","layouts/display.cfg.previous"));
    raw[BR_VIEW_BYTES+2]=BR_LAYOUTS;
    raw[BR_VIEW_BYTES+3]=255-BR_LAYOUTS;
    f=fopen("layouts/display.cfg","wb");
    assert(f && fwrite(raw,1,sizeof raw,f)==sizeof raw && !fclose(f));
    assert(!br_preferences_read("layouts/display.cfg",&after));
    after=br_preferences_load("layouts");
    assert(br_preferences_equal(&after,&saved));
    fail_publish=true;
    assert(!br_preferences_save("layouts",p));
    fail_publish=false;
    after=br_preferences_load("layouts");
    assert(br_preferences_equal(&after,&saved));
    assert(br_preferences_save("layouts",p));
    for (unsigned v=BR_FAVORITES;v<=BR_GROUP;v++) p.layouts[v-1]=BR_INHERIT;
    assert(br_preferences_save("layouts",p));
    struct stat s;
    assert(!stat("layouts/display.cfg",&s) && s.st_size==BR_VIEW_BYTES);
    p.remember=false;
    br_preferences_track(&p,&(BrCardView){0});
    assert(br_preferences_save("layouts",p));
    assert(!stat("layouts/display.cfg",&s) && s.st_size==12);
    p.remember=true;
    p.last.type=BR_RECENT;
    p.layouts[BR_RECENT-1]=BR_LIST;
    assert(br_preferences_save("layouts",p));
    assert(br_preferences_read("layouts/display.cfg",&after) && br_preferences_equal(&after,&p));
    p.last=(BrCardView){BR_GROUP,"Recent",BR_FAVORITES};
    p.layouts[BR_GROUP-1]=BR_GRID;
    assert(br_preferences_save("layouts",p));
    assert(br_preferences_read("layouts/display.cfg",&after) && br_preferences_equal(&after,&p));
    p.layouts[0]=255;
    assert(!br_preferences_save("layouts",p));
}
static void scoped_settings(void) {
    assert(!mkdir("scoped",0700));
    const char *path="scoped/display.cfg", *previous="scoped/display.cfg.previous";
    BrLibraryPrefs first={.region=1,.quality=2,.remember=true,.last={BR_GROUP,"Weekend",BR_FAVORITES}};
    BrLibraryPrefs second={.region=8,.quality=1,.remember=true,.last={BR_GROUP,"Local",BR_SWITCH1}};
    BrLibraryPrefs third={.region=3,.quality=0,.remember=true,.last={BR_GROUP,"New",BR_SWITCH2}};
    assert(br_preferences_save("scoped",first));
    BrLibraryPrefs cached=br_preferences_load("scoped");
    assert(br_preferences_equal(&cached,&first));
    assert(br_preferences_commit("scoped",second,&cached));
    BrLibraryPrefs restored;
    assert(br_preferences_read(previous,&restored) && br_preferences_equal(&restored,&first));
    // Another writer updated the entire preferences record. Neither the
    // automatic view change nor the explicit draft may undo it.
    assert(!br_remember_view("scoped",&cached,&third.last));
    assert(!br_preferences_commit("scoped",third,&cached));
    assert(br_preferences_equal(&cached,&first));
    assert(br_preferences_read(path,&restored) && br_preferences_equal(&restored,&second));
    flip_layout=true;
    assert(!br_preferences_commit("scoped",third,&second));
    flip_layout=false;
    for (unsigned i=0;i<2;++i) {
        read_error=i?previous:path;
        assert(!br_preferences_commit("scoped",third,&second));
        read_error=NULL;
        assert(br_preferences_read(path,&restored) && br_preferences_equal(&restored,&second));
        assert(br_preferences_read(previous,&restored) && br_preferences_equal(&restored,&first));
    }
    // A corrupted primary after a successful publication falls back to
    // the previous complete scoped folder, even across a failed retry.
    assert(!truncate(path,11));
    restored=br_preferences_load("scoped");
    assert(br_preferences_equal(&restored,&first));
    fail_publish=true;
    assert(!br_preferences_commit("scoped",third,&restored));
    fail_publish=false;
    assert(br_preferences_read(previous,&restored) && br_preferences_equal(&restored,&first));
    assert(br_preferences_commit("scoped",second,&first));
    assert(br_preferences_read(previous,&restored) && br_preferences_equal(&restored,&first));
    assert(br_preferences_save("scoped",third));
    assert(!rename(path,"scoped/incoming"));
    assert(br_preferences_save("scoped",first));
    replace_while_staging=true;
    assert(!br_preferences_commit("scoped",second,&first) && !replace_while_staging);
    assert(br_preferences_read(path,&restored) && br_preferences_equal(&restored,&third));
    BrLibraryPrefs reset={0};
    assert(br_preferences_commit("scoped",reset,&third));
    assert(access(previous,F_OK) && errno==ENOENT);
    assert(br_preferences_read(path,&restored) && br_preferences_equal(&restored,&reset));
    puts("PASS scoped settings, stale edits, card changes during write, read errors, fallback after corruption, failed retry and opt-out");
}

static void themes(void) {
    assert(!mkdir("themes",0700));
    const char *path="themes/display.cfg";
    BrLibraryPrefs p=br_preferences_load("themes");
    assert(p.theme==BR_CLASSIC && br_library_theme(255)==br_library_theme(BR_CLASSIC));
    for (unsigned i=0;i<BR_THEME_COUNT;i++) {
        p.theme=i;
        assert(br_preferences_save("themes",p));
        BrLibraryPrefs restored=br_preferences_load("themes");
        assert(br_preferences_equal(&p,&restored));
        struct stat st;
        assert(!stat(path,&st) && st.st_size==(i?BR_THEME_BYTES:12));
    }
    BrLibraryPrefs prev=p;
    p=(BrLibraryPrefs){.theme=BR_DUSK,.remember=true,.last={BR_GROUP,"Sunset",BR_SWITCH1},.region=4};
    br_layout_step(&p,BR_FAVORITES,true);
    flip_layout=true;
    assert(!br_preferences_commit("themes",p,&prev));
    flip_layout=false;
    assert(br_preferences_load("themes").theme==BR_CONTRAST);
    assert(br_preferences_commit("themes",p,&prev));
    BrLibraryPrefs readback=br_preferences_load("themes");
    assert(br_preferences_equal(&readback,&p));
    assert(!br_preferences_save("themes",(BrLibraryPrefs){.theme=BR_THEME_COUNT}));
    int fd=open(path,O_WRONLY);
    unsigned char bad[]={BR_THEME_COUNT,255-BR_THEME_COUNT};
    assert(fd>=0 && pwrite(fd,bad,sizeof bad,BR_SCOPE_BYTES)==2 && !close(fd));
    assert(!br_preferences_read(path,&readback));
    readback=br_preferences_load("themes");
    assert(br_preferences_equal(&readback,&prev));
    assert(br_preferences_commit("themes",(BrLibraryPrefs){0},&prev));
    assert(br_preferences_load("themes").theme==BR_CLASSIC);
    assert(!br_preferences_load("themes").sounds);
    p.sounds=BR_SOUND_LEVELS;
    assert(!br_preferences_save("themes",p));
    for (unsigned level=1;level<BR_SOUND_LEVELS;level++) {
        p.sounds=level;
        assert(br_preferences_save("themes",p));
        readback=br_preferences_load("themes");
        assert(br_preferences_equal(&p,&readback));
    }
    p=(BrLibraryPrefs){.sounds=1};
    assert(br_preferences_save("themes",p));
    readback=br_preferences_load("themes");
    assert(br_preferences_equal(&p,&readback) && readback.theme==BR_CLASSIC);
    assert(br_preferences_save("themes",(BrLibraryPrefs){0}));
    assert(!br_preferences_load("themes").sounds);
    puts("PASS all themes, menu sounds, scoped layout, wrong value readback, invalid index, fallback and reset");
}

int main(void) {
    assert(!mkdir("densities",0700));
    for (unsigned i=0;i<36;++i) {
        BrLibraryPrefs prefs={.large={i%2,i/2%2},.gap={i/4%3,i/12},.theme=i%4,.remember=true};
        assert(br_preferences_save("densities",prefs));
        BrLibraryPrefs loaded=br_preferences_load("densities");
        assert(br_preferences_equal(&prefs,&loaded));
    }
    assert(!br_preferences_valid((BrLibraryPrefs){.gap={0,3}}));
    assert(!br_preferences_valid((BrLibraryPrefs){.large={2,0}}));
    themes();
    assert(!mkdir("cover-settings",0700) && !chdir("cover-settings") && !mkdir("cards",0700));
    filtered_layouts();
    scoped_settings();
    BrLibraryPrefs p=br_preferences_load("cards");
    assert(!p.region && !p.quality);
    p.region=3; p.quality=2;
    assert(br_preferences_save("cards",p));
    assert(!rename("cards/display.cfg","cards/display.cfg.previous"));
    FILE *f=fopen("cards/display.cfg","wb");
    assert(f && fputs("BRVIEW01",f)>0 && !fclose(f));
    BrLibraryPrefs restored=br_preferences_load("cards");
    assert(restored.region==3 && restored.quality==2);
    assert(!mkdir("cards/display.cfg.tmp",0700));
    assert(!br_preferences_save("cards",p) && !rmdir("cards/display.cfg.tmp"));
    fail_publish=true;
    assert(!br_preferences_save("cards",p));
    assert(br_preferences_load("cards").quality==2);
    fail_publish=false;
    assert(br_preferences_save("cards",p));
    assert(!br_preferences_save("",p) && !br_preferences_save("cards",(BrLibraryPrefs){.quality=42}));
    assert(br_preferences_load("cards").quality==2 && !br_preferences_load("cards").list);
    p.list=true;
    flip_layout=true;
    assert(!br_preferences_save("cards",p));
    flip_layout=false;
    assert(!br_preferences_load("cards").list);
    assert(br_preferences_save("cards",p));
    restored=br_preferences_load("cards");
    assert(restored.list && restored.quality==2 && restored.region==3);
    p.remember=true;
    // The real menu saves the opt-in before automatic view changes.
    assert(br_preferences_commit("cards",p,&restored));
    BrCardView view={BR_GROUP,"Été 2026"};
    assert(br_remember_view("cards",&p,&view));
    restored=br_preferences_load("cards");
    assert(restored.remember && br_preferences_equal(&p,&restored));
    unsigned before=writes;
    assert(br_remember_view("cards",&p,&view));
    assert(br_remember_view("cards",&p,&(BrCardView){BR_SEARCH,"private search"}));
    assert(before==writes && !strcmp(p.last.query,view.query));
    assert(!br_remember_view("cards",&p,&(BrCardView){BR_GROUP,""}));
    assert(!br_remember_view("cards",&p,&(BrCardView){.type=1000}));
    assert(!br_remember_view("cards",&p,&(BrCardView){BR_GROUP,"123456789012345678901234567890123456789012345678"}));
    assert(!br_remember_view("cards",&p,&(BrCardView){BR_GROUP,"broken\nname"}));
    assert(br_remember_view("cards",&p,&(BrCardView){.type=BR_FAVORITES}));
    restored=br_preferences_load("cards");
    assert(restored.last.type==BR_FAVORITES && !*restored.last.query && restored.list);
    assert(!rename("cards/display.cfg","cards/display.cfg.previous"));
    f=fopen("cards/display.cfg","wb");
    unsigned char bad[BR_VIEW_BYTES]={0};
    memcpy(bad,"BRVIEW02",8);
    assert(f && fwrite(bad,1,sizeof bad,f)==sizeof bad && !fclose(f));
    assert(br_preferences_load("cards").last.type==BR_FAVORITES);
    p.remember=false;
    br_preferences_track(&p,&view);
    assert(br_preferences_save("cards",p) && !br_preferences_load("cards").remember);
    struct stat info;
    assert(!stat("cards/display.cfg",&info) && info.st_size==12);
    for (size_t count=0;count<=34;count++) {
        assert(!br_list_step(0,count,8,0,-1));
        for (size_t j=0;j<count;j++) {
            size_t first=br_list_first(j,8);
            assert(first<=j && j<first+8 && first%8==0);
            assert(br_list_step(j,count,8,0,-1)==(j ? j-1 : 0));
            assert(br_list_step(j,count,8,0,1)==(j+1<count ? j+1 : j));
            assert(br_list_step(j,count,8,-1,0)==(j<8 ? 0 : j-8));
            assert(br_list_step(j,count,8,0,2)==(j+8<count ? j+8 : count-1));
        }
    }
    puts("PASS list navigation, partial pages, layout persistence and existing grid preferences");
    BrArtRequest r={.dir="cards",.code="AC123",.preferences=p};
    responses[0]=404; responses[1]=-1; responses[2]=200;
    run(&r);
    assert(calls==3 && imports==1 && r.result==1 && !r.not_found);
    assert(!strcmp(urls[0],"https://art.gametdb.com/switch/coverHQ/JA/AC123.jpg"));
    assert(strstr(urls[1],"/coverM/JA/") && strstr(urls[2],"/cover/JA/"));
    for (unsigned i=0;i<9;i++) responses[i]=404;
    run(&r);
    assert(calls==7 && !r.result && !imports && r.not_found && strstr(urls[3],"/cover/US/"));
    assert(strstr(urls[4],"/cover/EN/") && strstr(urls[5],"/cover/FR/"));
    r.preferences.region=10;
    run(&r);
    assert(calls==8 && strstr(urls[0],"/coverHQ/RU/"));
    responses[0]=503;
    run(&r);
    assert(calls==1 && !r.result && !r.not_found);
    responses[0]=404; cancel_at=2;
    run(&r);
    assert(calls==1 && !r.result && !r.not_found);
    cancel_at=0;
    r.preferences.region=99;
    run(&r);
    assert(calls==5 && strstr(urls[0],"/cover/US/") && r.not_found);
    responses[0]=-1;
    run(&r);
    assert(r.not_found && strstr(r.status,"1 MiB"));
    strcpy(r.code,"A/123");
    run(&r);
    assert(!calls && !imports && !r.result);
    puts("PASS cover size and region fallback, request bounds, interruption and setting recovery");
}
