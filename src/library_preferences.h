// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "settings.h"
#include "library_cards.h"
#include "library_theme.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    unsigned region, quality, theme, sounds;
    unsigned char large[2], gap[2]; // Handheld and docked. Defaults are zero.
    bool list,remember;
    BrCardView last;
    unsigned char layouts[BR_GROUP]; // Views 1..BR_GROUP. All games supplies the default.
} BrLibraryPrefs;
enum { BR_VIEW_NAME=sizeof ((BrCard *)0)->collection, BR_VIEW_BYTES=12+2*(1+BR_VIEW_NAME) };
enum { BR_ART_REGIONS=12, BR_ART_QUALITIES=3 };
enum { BR_INHERIT, BR_GRID, BR_LIST, BR_LAYOUTS };
// v1-v6 stored Search and Collections in slots 4 and 5. Keep those
// byte offsets and add a new pair only when Recent needs to be persisted.
enum { BR_OLD_GROUP=5, BR_LAYOUT_BYTES=BR_VIEW_BYTES+2*(1+BR_OLD_GROUP), BR_SCOPE_BYTES=BR_LAYOUT_BYTES+2, BR_THEME_BYTES=BR_SCOPE_BYTES+2,
       BR_SOUND_BYTES=BR_THEME_BYTES+2, BR_RECENT_BYTES=BR_SOUND_BYTES+2, BR_STATUS_BYTES=BR_RECENT_BYTES+2, BR_SOUND_LEVELS=4 };
static const unsigned br_legacy_views[BR_OLD_GROUP]={BR_FAVORITES,BR_SWITCH1,BR_SWITCH2,BR_SEARCH,BR_GROUP};

static inline unsigned br_layout_override(const BrLibraryPrefs *p,unsigned type) {
    return type>BR_ALL && type<=BR_GROUP ? p->layouts[type-1] : BR_INHERIT;
}

static inline bool br_list_for_view(const BrLibraryPrefs *p,unsigned type) {
    unsigned mode=br_layout_override(p,type);
    return mode==BR_INHERIT ? p->list : mode==BR_LIST;
}

static inline void br_layout_step(BrLibraryPrefs *p,unsigned type,bool left) {
    if (type==BR_ALL) p->list=!p->list;
    else if (type<=BR_GROUP)
        p->layouts[type-1]=(p->layouts[type-1]+(left ? BR_LAYOUTS-1 : 1))%BR_LAYOUTS;
}

static inline bool br_custom_layouts(const BrLibraryPrefs *p) {
    for (unsigned i=0;i<BR_GROUP;i++) if (p->layouts[i]) return true;
    return false;
}

static inline bool br_preferences_valid(BrLibraryPrefs p) {
    for (unsigned i=0;i<2;i++) if (p.large[i]>1 || p.gap[i]>2) return false;
    if (p.region>=BR_ART_REGIONS || p.quality>=BR_ART_QUALITIES || p.theme>=BR_THEME_COUNT || p.sounds>=BR_SOUND_LEVELS) return false;
    for (unsigned i=0;i<BR_GROUP;i++) if (p.layouts[i]>=BR_LAYOUTS) return false;
    if (br_dynamic_view(p.last.type)) return p.remember && p.last.scope<=BR_SWITCH2 && !*p.last.query;
    if (p.last.scope && (p.last.type!=BR_GROUP || p.last.scope>BR_SWITCH2)) return false;
    if (p.last.type==BR_GROUP)
        return p.remember && *p.last.query && br_card_label(p.last.query,BR_VIEW_NAME);
    return p.last.type<BR_SEARCH && !*p.last.query && (p.remember || p.last.type==BR_ALL);
}

static inline bool br_preferences_equal(const BrLibraryPrefs *a,const BrLibraryPrefs *b) {
    return !memcmp(a->large,b->large,2) && !memcmp(a->gap,b->gap,2) && a->region==b->region && a->quality==b->quality && a->theme==b->theme && a->sounds==b->sounds && a->list==b->list &&
        !memcmp(a->layouts,b->layouts,sizeof a->layouts) &&
        a->remember==b->remember && a->last.type==b->last.type && a->last.scope==b->last.scope && !strcmp(a->last.query,b->last.query);
}

static inline void br_preferences_track(BrLibraryPrefs *p,const BrCardView *view) {
    if (!p->remember) p->last=(BrCardView){0};
    else if (view->type!=BR_SEARCH) p->last=*view;
}

static inline bool br_preferences_paths(const char *dir, char path[544],char previous[544],char tmp[544]) {
    if (!dir || !*dir || strlen(dir)>=512) return false;
    snprintf(path,544,"%s/display.cfg",dir);
    snprintf(previous,544,"%s/display.cfg.previous",dir);
    snprintf(tmp,544,"%s/display.cfg.tmp",dir);
    return true;
}

// Distinguish invalid contents from an unreadable card before replacing
// either copy. A failed read must never authorize removal.
static inline int br_preferences_probe(const char *path,BrLibraryPrefs *out) {
    struct stat s;
    if (lstat(path,&s)) return errno==ENOENT ? 0 : -1;
    if (!S_ISREG(s.st_mode)) return -1;
    if (s.st_size<12 || s.st_size>BR_STATUS_BYTES+4) return 0;
    FILE *f=fopen(path,"rb");
    if (!f) return -1;
    unsigned char data[BR_STATUS_BYTES+4]={0};
    bool ok=fread(data,1,sizeof data,f)==(size_t)s.st_size && fgetc(f)==EOF && !ferror(f);
    if (fclose(f) || !ok) return -1;
    unsigned style=0;
    if (!memcmp(data,"BRVIEW09",8)) {
        if (s.st_size<16) return 0;
        s.st_size-=4;
        const unsigned char *extra=data+s.st_size;
        if (extra[0]+extra[1]!=255 || extra[2]+extra[3]!=255 || !extra[2] || extra[2]>=64) return 0;
        data[7]=extra[0];
        style=extra[2];
    }
    if (s.st_size!=12 && s.st_size!=BR_VIEW_BYTES && s.st_size!=BR_LAYOUT_BYTES && s.st_size!=BR_SCOPE_BYTES && s.st_size!=BR_THEME_BYTES &&
        s.st_size!=BR_SOUND_BYTES && s.st_size!=BR_RECENT_BYTES && s.st_size!=BR_STATUS_BYTES) return 0;
    bool filtered=s.st_size==BR_STATUS_BYTES;
    bool recent=filtered || s.st_size==BR_RECENT_BYTES;
    bool sounds=recent || s.st_size==BR_SOUND_BYTES;
    bool themed=sounds || s.st_size==BR_THEME_BYTES;
    bool scoped=themed || s.st_size==BR_SCOPE_BYTES;
    bool layouts=scoped || s.st_size==BR_LAYOUT_BYTES;
    bool extended=layouts || s.st_size==BR_VIEW_BYTES;
    if (memcmp(data,filtered ? "BRVIEW08" : recent ? "BRVIEW07" : sounds ? "BRVIEW06" : themed ? "BRVIEW05" : scoped ? "BRVIEW04" : layouts ? "BRVIEW03" : extended ? "BRVIEW02" : "BRVIEW01",8) ||
            data[8]+data[10]!=255 || data[9]+data[11]!=255) return false;
    // Bits 0-1 keep the original quality. Grid settings retain the v1 bytes.
    BrLibraryPrefs p={.region=data[8],.quality=data[9]&~4u,.list=(data[9]&4u)!=0};
    for (unsigned i=0;i<2;i++,style>>=3) {
        p.large[i]=style&1;
        p.gap[i]=(style>>1)&3;
    }
    if (extended) {
        for (size_t i=12;i<(size_t)s.st_size;i+=2)
            if (data[i]+data[i+1]!=255) return false;
        if (layouts) {
            if (data[BR_VIEW_BYTES]>1) return false;
            p.remember=data[BR_VIEW_BYTES]!=0;
            for (unsigned i=0;i<BR_OLD_GROUP;i++) p.layouts[br_legacy_views[i]-1]=data[BR_VIEW_BYTES+2+2*i];
        } else p.remember=true;
        if (data[12]>BR_OLD_GROUP+(unsigned)recent) return false;
        p.last.type=data[12]>BR_OLD_GROUP ? BR_RECENT : data[12] ? br_legacy_views[data[12]-1] : BR_ALL;
        if (recent) {
            p.layouts[BR_RECENT-1]=data[BR_SOUND_BYTES];
            if (!filtered && !p.layouts[BR_RECENT-1] && p.last.type!=BR_RECENT) return false;
        }
        if (filtered) {
            if (data[12] || data[BR_RECENT_BYTES]<1 || data[BR_RECENT_BYTES]>2) return false;
            p.last.type=data[BR_RECENT_BYTES]==1 ? BR_READY : BR_ATTENTION;
        }
        if (scoped) {
            p.last.scope=data[BR_LAYOUT_BYTES];
            if (!themed && !p.last.scope) return false;
        }
        if (themed) {
            p.theme=data[BR_SCOPE_BYTES];
            if (!sounds && !p.theme) return false;
        }
        if (sounds) {
            p.sounds=data[BR_THEME_BYTES];
            if (!recent && !p.sounds) return false;
        }
        for (size_t i=0;i<BR_VIEW_NAME;i++) p.last.query[i]=(char)data[14+2*i];
        bool end=false;
        for (size_t i=0;i<BR_VIEW_NAME;i++) {
            if (!p.last.query[i]) end=true;
            else if (end) return false;
        }
    }
    if (!br_preferences_valid(p)) return false;
    *out=p;
    return true;
}

static inline bool br_preferences_read(const char *path,BrLibraryPrefs *out) {
    return br_preferences_probe(path,out)==1;
}

static inline BrLibraryPrefs br_preferences_load(const char *dir) {
    char path[544],previous[544],tmp[544];
    BrLibraryPrefs p={0};
    if (br_preferences_paths(dir,path,previous,tmp) && !br_preferences_read(path,&p))
        br_preferences_read(previous,&p);
    return p;
}

static inline bool br_preferences_commit(const char *dir,BrLibraryPrefs p,const BrLibraryPrefs *expected) {
    char path[544],previous[544],tmp[544];
    if (!br_preferences_valid(p) || !br_preferences_paths(dir,path,previous,tmp)) return false;
    struct stat st;
    bool active=!lstat(path,&st);
    if (active ? !S_ISREG(st.st_mode) : errno!=ENOENT) return false;
    if (!lstat(tmp,&st)) {
        if (!S_ISREG(st.st_mode) || unlink(tmp)) return false;
    } else if (errno!=ENOENT) return false;
    int fd=open(tmp,O_CREAT|O_EXCL|O_WRONLY,0600);
    if (fd<0) return false;
    // Keep the 12-byte file unchanged unless the user opts in. Search text
    // and the library cursor are never serialized here.
    unsigned char data[BR_STATUS_BYTES+4]="BRVIEW01";
    size_t bytes=12;
    const bool filtered=br_dynamic_view(p.last.type);
    const bool recent=filtered || p.last.type==BR_RECENT || p.layouts[BR_RECENT-1];
    const bool layouts=recent || br_custom_layouts(&p) || p.last.scope || p.theme || p.sounds;
    if (layouts || p.remember) {
        data[7]=layouts ? '3' : '2';
        bytes=layouts ? BR_LAYOUT_BYTES : BR_VIEW_BYTES;
        if (layouts) {
            data[BR_VIEW_BYTES]=p.remember;
            for (unsigned i=0;i<BR_OLD_GROUP;i++) data[BR_VIEW_BYTES+2+2*i]=p.layouts[br_legacy_views[i]-1];
        }
        if (p.last.scope) {
            data[7]='4';
            bytes=BR_SCOPE_BYTES;
            data[BR_LAYOUT_BYTES]=p.last.scope;
        }
        if (p.theme) {
            data[7]='5';
            bytes=BR_THEME_BYTES;
            data[BR_SCOPE_BYTES]=p.theme;
        }
        if (p.sounds) {
            data[7]='6';
            bytes=BR_SOUND_BYTES;
            data[BR_THEME_BYTES]=p.sounds;
        }
        if (recent) {
            data[7]='7';
            bytes=BR_RECENT_BYTES;
            data[BR_SOUND_BYTES]=p.layouts[BR_RECENT-1];
        }
        if (filtered) {
            data[7]='8';
            bytes=BR_STATUS_BYTES;
            data[BR_RECENT_BYTES]=p.last.type==BR_READY ? 1 : 2;
        }
        data[12]=filtered ? 0 : p.last.type==BR_GROUP ? BR_OLD_GROUP : p.last.type==BR_RECENT ? BR_OLD_GROUP+1 : p.last.type;
        for (size_t i=0;p.last.query[i];i++) data[14+2*i]=(unsigned char)p.last.query[i];
        for (size_t i=12;i<bytes;i+=2) data[i+1]=255-data[i];
    }
    data[8]=p.region; data[9]=p.quality | (p.list ? 4u : 0u); data[10]=255-data[8]; data[11]=255-data[9];
    unsigned style=p.large[0] | p.gap[0]<<1 | p.large[1]<<3 | p.gap[1]<<4;
    if (style) {
        data[bytes++]=data[7]; data[bytes++]=255-data[7];
        data[bytes++]=style; data[bytes++]=255-style;
        data[7]='9';
    }
    bool ok=write(fd,data,bytes)==(ssize_t)bytes && !fsync(fd);
    if (close(fd)) ok=false;
    BrLibraryPrefs readback;
    ok=ok && br_preferences_read(tmp,&readback) && br_preferences_equal(&p,&readback);
    // A user may have replaced the settings after the menu was opened.
    // Recheck the effective configuration even after a successful temp write.
    BrLibraryPrefs primary={0},backup={0};
    int now=ok ? br_preferences_probe(path,&primary) : -1;
    int prior=ok ? br_preferences_probe(previous,&backup) : -1;
    const BrLibraryPrefs *current=now>0 ? &primary : &backup;
    ok=now>=0 && prior>=0 && (!expected || br_preferences_equal(current,expected));
    if (ok) {
        bool present=!lstat(path,&st);
        ok=(present ? S_ISREG(st.st_mode) : errno==ENOENT) && present==active;
    }
    // Never rotate a broken primary over a valid backup.
    if (ok && active && !now && prior>0) {
        ok=!unlink(path);
        active=false;
    }
    // Opting out must not leave the last remembered folder in a fallback file.
    if (!p.remember && current->remember)
        return iz_finish_config(path,previous,tmp,active,ok);
    return iz_finish_config_retained(path,previous,tmp,active,ok);
}

static inline bool br_preferences_save(const char *dir,BrLibraryPrefs p) {
    return br_preferences_commit(dir,p,NULL);
}

static inline bool br_remember_view(const char *dir,BrLibraryPrefs *p,const BrCardView *view) {
    if (!p->remember) return true;
    BrLibraryPrefs next=*p;
    br_preferences_track(&next,view);
    if (br_preferences_equal(&next,p)) return true;
    if (!br_preferences_commit(dir,next,p)) return false;
    *p=next;
    return true;
}
