// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "settings.h"
#include "diagnostic_log.h"
#include "display_text.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

// This opt-in journal never changes launch settings or shortcut confirmations.
// Each entry is one user observation, never a cache of working title IDs.
#define BR_TEST_FILE "play-tests.txt"
#define BR_TEST_HEADER "BreRun play tests v1\n"
enum { BR_TEST_ROWS=128, BR_TEST_ROW=384, BR_TEST_MAX=BR_TEST_ROW*BR_TEST_ROWS+64 };
static const char *const br_test_labels[] = {"Choose result","Did not start","Black screen","Reached menu",
    "Reached gameplay","Saved in game","Reloaded save","Closed with error"};
enum { BR_TEST_OUTCOMES=sizeof br_test_labels / sizeof br_test_labels[0] };

static inline void br_test_field(char *out, size_t cap, const char *text) {
    br_display_copy(out,cap,text && *text ? text : "unknown");
    for (;*out;++out) if ((unsigned char)*out<32 || *out==127 || *out=='|') *out=' ';
}

static inline bool br_test_line(char row[BR_TEST_ROW], uint64_t game, uint64_t host, const char *title,
        const char *version, unsigned revision, bool switch2, const char *format, const char *build, bool layered,
        unsigned result, time_t now) {
    if (!game || !result || result>=BR_TEST_OUTCOMES) return false;
    char name[96], ver[20], app[28], source[32], stamp[28]="Time unknown";
    struct tm utc;
    if (now>0 && gmtime_r(&now,&utc)) strftime(stamp,sizeof stamp,"%Y-%m-%d %H:%M UTC",&utc);
    br_test_field(name,sizeof name,title);
    br_test_field(ver,sizeof ver,version);
    br_test_field(app,sizeof app,build);
    br_test_field(source,sizeof source,format);
    const int n=snprintf(row,BR_TEST_ROW,"%016llX|%s  ·  %s  ·  %s|%s  ·  %s  ·  Library %s (rev %u)|Host %016llX  ·  BreRun %s  ·  %s\n",
        (unsigned long long)game,name,layered?"LayeredFS":"Direct",br_test_labels[result],
        switch2 ? "Switch 2":"Switch 1",source,ver,revision,(unsigned long long)host,app,stamp);
    return n>0 && n<BR_TEST_ROW;
}

static inline bool br_test_valid(const char *text) {
    if (strncmp(text,BR_TEST_HEADER,sizeof BR_TEST_HEADER-1)) return false;
    const char *line=text+sizeof BR_TEST_HEADER-1;
    unsigned rows=0;
    while (*line) {
        size_t n=strcspn(line,"\n");
        if (++rows>BR_TEST_ROWS || n<24 || n>=BR_TEST_ROW-1 || line[n]!='\n' ||
            strspn(line,"0123456789ABCDEF")!=16 || line[16]!='|') return false;
        int bars=0;
        for (size_t i=0;i<n;++i) {
            if ((unsigned char)line[i]<32 || line[i]==127) return false;
            bars+=line[i]=='|';
        }
        if (bars!=3) return false;
        line+=n+1;
    }
    return true;
}

static inline bool br_test_read(const char *path, char *out, bool *active) {
    struct stat st;
    char backup[768];
    int n=snprintf(backup,sizeof backup,"%s.previous",path);
    if (n<0 || (size_t)n>=sizeof backup) return false;
    *active=!lstat(path,&st);
    if (!*active) {
        if (errno!=ENOENT) return false;
        if (lstat(backup,&st)) {
            if (errno!=ENOENT) return false;
            strcpy(out,BR_TEST_HEADER);
            return true;
        }
        path=backup;
    }
    if (!S_ISREG(st.st_mode) || st.st_size<=0 || st.st_size>=BR_TEST_MAX) return false;
    FILE *f=fopen(path,"rb");
    if (!f) return false;
    const size_t size=fread(out,1,BR_TEST_MAX,f);
    bool ok=size==(size_t)st.st_size && !ferror(f) && feof(f) && !memchr(out,0,size);
    if (fclose(f) || !ok) return false;
    out[size]=0;
    return br_test_valid(out);
}

static inline bool br_test_store(const char *self, const char *row) {
    char path[704],tmp[768],prev[768];
    if (!row || !*row || strlen(row)>=BR_TEST_ROW || !iz_app_data_prepare(self) ||
        !iz_app_data_path(self,BR_TEST_FILE,path,sizeof path)) return false;
    char *old=malloc(BR_TEST_MAX), *next=malloc(BR_TEST_MAX);
    bool active=false, ok=old && next && br_test_read(path,old,&active);
    if (ok) {
        strcpy(next,BR_TEST_HEADER);
        strcat(next,row);
        ok=br_test_valid(next) && strchr(row,'\n')==row+strlen(row)-1;
    }
    if (ok) {
        const char *first=old+sizeof BR_TEST_HEADER-1, *end=first;
        for (unsigned i=1;i<BR_TEST_ROWS && *end;++i) end=strchr(end,'\n')+1;
        strncat(next,first,(size_t)(end-first));
        snprintf(prev,sizeof prev,"%s.previous",path);
        struct stat st;
        ok=lstat(prev,&st) ? errno==ENOENT : S_ISREG(st.st_mode);
    }
    int fd=-1;
    for (unsigned i=0;ok && i<8;++i) {
        snprintf(tmp,sizeof tmp,"%s.%u.tmp",path,i);
        fd=open(tmp,O_CREAT|O_EXCL|O_WRONLY,0600);
        if (fd>=0 || errno!=EEXIST) break;
    }
    if (fd>=0) {
        const size_t bytes=strlen(next);
        ok=write(fd,next,bytes)==(ssize_t)bytes && !fsync(fd);
        if (close(fd)) ok=false;
        // A second observation may have arrived while the new file was
        // being written. Never replace a changed or unreadable journal.
        char *check=ok ? malloc(BR_TEST_MAX) : NULL;
        bool written=false,current=false;
        ok=check && br_test_read(tmp,check,&written) && written && !strcmp(next,check) &&
            br_test_read(path,check,&current) && current==active && !strcmp(old,check);
        free(check);
        ok=iz_finish_config_retained(path,prev,tmp,active,ok);
    } else ok=false;
    free(old); free(next);
    return ok;
}

static inline bool br_test_view(const char *self,uint64_t title,IzDiagnosticLog *view) {
    char path[704],filter[24];
    if (!iz_app_data_path(self,BR_TEST_FILE,path,sizeof path)) return false;
    char *data=malloc(BR_TEST_MAX);
    bool active=false;
    if (!data || !br_test_read(path,data,&active)) { free(data); return false; }
    snprintf(filter,sizeof filter,"%016llX|",(unsigned long long)title);
    IzDiagnosticLog log={.text=calloc(1,1)};
    bool ok=iz_append_diagnostic_note(&log,"User reports   ·   Last 128 tests   ·   Newest first\n"
        "Version and host refer to the library and console when the result was recorded.\n");
    unsigned shown=0;
    for (char *p=data+sizeof BR_TEST_HEADER-1;ok && *p;) {
        char *end=strchr(p,'\n');
        *end=0;
        if (!title || !strncmp(p,filter,17)) {
            char *info=p+17,*edition=strchr(info,'|'),*env=strchr(edition+1,'|');
            p[16]=0;
            *edition++=0;
            *env++=0;
            char block[BR_TEST_ROW+40];
            snprintf(block,sizeof block,"\n%s\n%s  ·  %s\n%s",info,p,edition,env);
            ok=iz_append_diagnostic_note(&log,block);++shown;
        }
        p=end+1;
    }
    if (ok && !shown) ok=iz_append_diagnostic_note(&log,"\nNo results recorded yet.");
    free(data);
    if (!ok) {free(log.text);return false;}
    free(view->text);
    *view=log;
    return true;
}
