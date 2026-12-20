// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <string.h>
#include <strings.h>
#include <stdbool.h>
#include <stdint.h>

typedef bool (*BrReviewStop)(void *);
typedef void (*BrReviewLine)(void *,const char *);

static inline bool br_review_regular(const char *file,struct stat *st,uint64_t size) {
    if (!file || strncmp(file,"sdmc:/",6) || !file[6] || strlen(file)>=512 || strpbrk(file+6,":\\~\t\n\r")) return false;
    char path[512];
    strcpy(path,file);
    for (char *p=path+6;;) {
        char *end=strchr(p,'/');
        if (end) *end=0;
        size_t n=strlen(p);
        if (!n || p[0]=='.' || p[n-1]=='.' || p[n-1]==' ' || lstat(path,st)) return false;
        if (!end) return S_ISREG(st->st_mode) && size && st->st_size>0 && (uint64_t)st->st_size==size;
        if (!S_ISDIR(st->st_mode)) return false;
        *end='/';
        p=end+1;
    }
}
// A volume can return zero for every inode. In that case handle ambiguous
// non-ASCII case variants conservatively rather than unlinking a FAT alias.
static inline bool br_review_distinct(const char *a,const char *b) {
    for (;*a && *b;++a,++b) {
        unsigned x=(unsigned char)*a,y=(unsigned char)*b;
        if (x==y) continue;
        if (x>=128 || y>=128) return false;
        if (x>='a' && x<='z') x-=32;
        if (y>='a' && y<='z') y-=32;
        if (x!=y) return true;
    }
    return *a!=*b;
}
static inline bool br_review_unchanged(const struct stat *a,const struct stat *b) {
    return S_ISREG(b->st_mode) && a->st_dev==b->st_dev && a->st_ino==b->st_ino &&
        a->st_size==b->st_size && a->st_mtime==b->st_mtime && a->st_ctime==b->st_ctime;
}

// Full byte comparison on the file worker. No trust in names, cached IDs or equal lengths.
static inline bool br_review_match(const char *a,const char *b,uint64_t size,
                                   BrReviewStop stop,BrReviewLine line,void *context) {
    struct stat one,two,st;
    if (!a || !b || !br_review_distinct(a,b) || stop(context) ||
        !br_review_regular(a,&one,size) || !br_review_regular(b,&two,size) ||
        (one.st_ino && one.st_dev==two.st_dev && one.st_ino==two.st_ino)) return false;
    enum { BLOCK=256*1024 };
    unsigned char *buf=malloc(2*BLOCK);
    if (!buf) return false;
    FILE *left=fopen(a,"rb"),*right=fopen(b,"rb");
    bool same=left && right && !fstat(fileno(left),&st) && br_review_unchanged(&one,&st) &&
              !fstat(fileno(right),&st) && br_review_unchanged(&two,&st);
    uint64_t done=0;
    while (same && done<size) {
        if (stop(context)) { same=false; break; }
        if (line && !(done%(16*1024*1024))) {
            char progress[112];
            snprintf(progress,sizeof progress,"Comparing files  %llu / %llu MiB",
                     (unsigned long long)(done>>20),(unsigned long long)((size-1)/1048576+1));
            line(context,progress);
        }
        size_t n=size-done>BLOCK ? BLOCK : (size_t)(size-done);
        same=fread(buf,1,n,left)==n && fread(buf+BLOCK,1,n,right)==n && !memcmp(buf,buf+BLOCK,n);
        done+=n;
    }
    if (same) same=fgetc(left)==EOF && fgetc(right)==EOF && !ferror(left) && !ferror(right);
    if (left && fclose(left)) same=false;
    if (right && fclose(right)) same=false;
    free(buf);
    return same && !stop(context) && br_review_regular(a,&st,size) && br_review_unchanged(&one,&st) &&
           br_review_regular(b,&st,size) && br_review_unchanged(&two,&st);
}
